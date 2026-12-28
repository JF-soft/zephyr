/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX795F512L Ethernet MAC driver (RMII, DP83848C on DM320004).
 * Register and descriptor facts: pic32mx_regs.h, DS61155A §35.4.9/35.4.10.
 */

#define DT_DRV_COMPAT microchip_pic32mx_eth

#include <zephyr/device.h>
#include <zephyr/drivers/mdio.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/net/mii.h>
#include <zephyr/net/phy.h>
#include <zephyr/sys/util.h>

#include <pic32mx_regs.h>

#define LOG_MODULE_NAME eth_pic32mx
#define LOG_LEVEL       CONFIG_ETHERNET_LOG_LEVEL
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(LOG_MODULE_NAME);

#define ETH_IRQ       48
#define RX_DESC_COUNT 4
#define RX_BUF_SIZE   1536
#define TX_BUF_SIZE   1536

struct eth_desc {
	uint32_t control;
	uint32_t address;
	uint32_t status1;
	uint32_t status2;
	uint32_t next;
};

struct eth_pic32mx_config {
	uint32_t base;
	const struct device *phy;
};

struct eth_pic32mx_data {
	struct net_if *iface;
	uint8_t mac_addr[6];
	struct k_work rx_work;
	/* PIC32MX-FIX-4: add 'struct k_sem tx_sem;' here (init to 1/1 in
	 * eth_pic32mx_init) to serialize the single TX descriptor.
	 */
	struct eth_desc tx_desc __aligned(16);
	uint8_t tx_buf[TX_BUF_SIZE] __aligned(16);
	struct eth_desc rx_desc[RX_DESC_COUNT] __aligned(16);
	uint8_t rx_buf[RX_DESC_COUNT][RX_BUF_SIZE] __aligned(16);
	uint32_t rx_idx;
};

static inline volatile uint32_t *eth_reg(const struct device *dev, uint32_t off)
{
	const struct eth_pic32mx_config *cfg = dev->config;

	return (volatile uint32_t *)(cfg->base + off);
}

static inline uint32_t phys_addr(const void *ptr)
{
	return (uint32_t)(uintptr_t)ptr & 0x1FFFFFFFU;
}

static inline void *kva1(uint32_t phys)
{
	return (void *)(uintptr_t)(phys | 0xA0000000U);
}

static void eth_pic32mx_isr(const void *arg)
{
	const struct device *dev = arg;
	struct eth_pic32mx_data *data = dev->data;
	uint32_t irq;

	irq = *eth_reg(dev, ETHIRQ_OFF);
	/* PIC32MX-FIX-4: on ETHIRQ_TXDONE or ETHIRQ_TXABORT, give tx_sem so a
	 * waiting send proceeds (and so a timeout is not the only recovery
	 * path). TXABORT needs ETHIEN_TXABORTIE enabled in eth_pic32mx_init
	 * and defined in pic32mx_regs.h (BIT(2)); the clear mask below
	 * already includes ETHIRQ_TXABORT.
	 */
	/* ETHIRQ bits are persistent until explicitly cleared. */
	*eth_reg(dev, ETHIRQ_CLR) = irq & (ETHIRQ_TXDONE | ETHIRQ_TXABORT |
					  ETHIRQ_RXDONE | ETHIRQ_RXACT |
					  ETHIRQ_RXBUFNA | ETHIRQ_RXOVFLW);
	if ((irq & (ETHIRQ_RXDONE | ETHIRQ_PKTPEND | ETHIRQ_RXACT |
		    ETHIRQ_RXBUFNA | ETHIRQ_RXOVFLW)) != 0U) {
		*eth_reg(dev, ETHIEN_CLR) = ETHIEN_PKTPENDIE;
		k_work_submit(&data->rx_work);
	}
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_ETH_IF;
}

static void eth_pic32mx_rx_work(struct k_work *work)
{
	struct eth_pic32mx_data *data = CONTAINER_OF(work, struct eth_pic32mx_data, rx_work);
	const struct device *dev = DEVICE_DT_INST_GET(0);

	/* PIC32MX-FIX-3: every error path below breaks out WITHOUT returning
	 * the descriptor, without ETHCON1_BUFCDEC and without advancing
	 * rx_idx. BUFCNT (incremented by hardware per descriptor, decremented
	 * by software via BUFCDEC) then saturates at 0xFF and PKTPEND stays
	 * asserted while BUFCNT != 0; re-enabling PKTPENDIE at the end of
	 * this work causes an immediate interrupt storm and RX stops.
	 * For each error: discard, return the descriptor (EOWN), BUFCDEC once
	 * PER DESCRIPTOR (after EOWN, so RXDMA can refetch), advance rx_idx
	 * and continue. For frames split over descriptors, keep discarding
	 * until EOP, returning/decrementing each descriptor; note that with
	 * RXBUFSZ=EMAC1MAXF=1536 this is defensive rather than the common
	 * path. Use LOG_WRN_RATELIMIT instead of LOG_ERR for these drops.
	 * See docs/pic32mx-fixes-review.md in the workspace root.
	 */
	for (;;) {
		struct eth_desc *desc = &data->rx_desc[data->rx_idx];
		uint32_t ctrl = desc->control;
		uint16_t len;
		struct net_pkt *pkt;
		int ret;

		if ((ctrl & ED_EOWN) != 0U) {
			break;
		}
		/* PIC32MX-FIX-3: also the entry point for SOP/EOP-split
		 * frames; discard up to EOP, do not break the loop.
		 */
		if ((ctrl & (ED_SOP | ED_EOP)) != (ED_SOP | ED_EOP) ||
		    (desc->status2 & BIT(23)) == 0U) {
			LOG_ERR("RX descriptor error ctrl=%08x rsv=%08x",
				ctrl, desc->status2);
			break;
		}
		/* DS61155A §35.4.1.7: the 4-byte FCS is stored in the RX buffer. */
		len = (uint16_t)((ctrl & ED_BYTE_COUNT) >> 16);
		/* PIC32MX-FIX-3: discard-and-continue, rate-limited log. */
		if (len < 4U || len > RX_BUF_SIZE) {
			LOG_ERR("Invalid RX length %u", len);
			break;
		}
		len -= 4U;

		pkt = net_pkt_alloc_with_buffer(data->iface, len, AF_UNSPEC, 0, K_NO_WAIT);
		/* PIC32MX-FIX-3: net_pkt exhaustion is the acceptance-case
		 * failure (few buffers + ping -f/zperf); must not strand the
		 * descriptor or the shell will stop responding.
		 */
		if (pkt == NULL) {
			LOG_ERR("No RX packet buffer");
			break;
		}
		ret = net_pkt_write(pkt, kva1(desc->address), len);
		/* PIC32MX-FIX-3: unref, discard descriptor, continue. */
		if (ret < 0) {
			LOG_ERR("RX copy failed (%d)", ret);
			net_pkt_unref(pkt);
			break;
		}
		net_pkt_set_iface(pkt, data->iface);
		ret = net_recv_data(data->iface, pkt);
		if (ret < 0) {
			net_pkt_unref(pkt);
		}

		/* PIC32MX-FIX-4: compiler_barrier() before writing EOWN
		 * (descriptor handover to RX DMA). compiler_barrier() is
		 * sufficient here: PIC32MX795F512L has no data cache and KSEG0
		 * cacheability stays disabled.
		 */
		/* PIC32MX-FIX-3: do this for error paths too, one BUFCDEC per
		 * descriptor, always AFTER EOWN.
		 */
		/* Return descriptor and buffer to the RX DMA. */
		desc->next = phys_addr(&data->rx_desc[(data->rx_idx + 1U) % RX_DESC_COUNT]);
		desc->control = ED_NPV | ED_EOWN;
		*eth_reg(dev, ETHCON1_SET) = ETHCON1_BUFCDEC;
		data->rx_idx = (data->rx_idx + 1U) % RX_DESC_COUNT;
	}

	/* PIC32MX-FIX-3: PKTPEND is a level status bit (BUFCNT != 0), not a
	 * clearable flag: only a correct discard+return+BUFCDEC loop makes
	 * re-enabling PKTPENDIE here safe.
	 */
	*eth_reg(dev, ETHIEN_SET) = ETHIEN_PKTPENDIE;
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_ETH_IF;
}

static int eth_pic32mx_send(const struct device *dev, struct net_pkt *pkt)
{
	struct eth_pic32mx_data *data = dev->data;
	struct net_buf *frag;
	size_t len = 0;

	/* PIC32MX-FIX-4: replace -EBUSY with k_sem_take(&data->tx_sem,
	 * K_MSEC(...)) and let the ISR give the semaphore on TXDONE/TXABORT.
	 * A negative return from L2 send is dropped with a ratelimited
	 * warning (subsys/net/ip/net_if.c:323-328, ethernet.c:1129-1133);
	 * there is no retry, hence the "send" errors under zperf.
	 */
	if ((data->tx_desc.control & ED_EOWN) != 0U) {
		return -EBUSY;
	}

	for (frag = pkt->frags; frag != NULL; frag = frag->frags) {
		if (len + frag->len > TX_BUF_SIZE) {
			return -EMSGSIZE;
		}
		memcpy(&data->tx_buf[len], frag->data, frag->len);
		len += frag->len;
	}
	if (len == 0U) {
		return -EINVAL;
	}

	data->tx_desc.address = phys_addr(data->tx_buf);
	data->tx_desc.status1 = 0;
	data->tx_desc.status2 = 0;
	data->tx_desc.next = phys_addr(&data->tx_desc);
	/* PIC32MX-FIX-4: compiler_barrier() immediately before writing EOWN,
	 * and another one before TXRTS below, so descriptor setup cannot be
	 * reordered past the volatile MMIO store.
	 */
	/* Set EOWN last to avoid a race with the TX DMA. */
	data->tx_desc.control = ED_SOP | ED_EOP | ED_NPV |
				((uint32_t)len << 16) | ED_EOWN;
	*eth_reg(dev, ETHCON1_SET) = ETHCON1_TXRTS;
	return 0;
}

static void eth_pic32mx_phy_link_cb(const struct device *pdev,
				    struct phy_link_state *state,
				    void *user_data);

static void eth_pic32mx_iface_init(struct net_if *iface)
{
	const struct device *dev = net_if_get_device(iface);
	const struct eth_pic32mx_config *cfg = dev->config;
	struct eth_pic32mx_data *data = dev->data;
	struct phy_link_state state;

	data->iface = iface;
	net_if_set_link_addr(iface, data->mac_addr, sizeof(data->mac_addr),
			     NET_LINK_ETHERNET);
	ethernet_init(iface);
	net_if_carrier_off(iface);
	if (device_is_ready(cfg->phy)) {
		if (phy_get_link_state(cfg->phy, &state) == 0) {
			net_eth_carrier_set(iface, state.is_up);
		}
		phy_link_callback_set(cfg->phy, eth_pic32mx_phy_link_cb, (void *)dev);
	}
}

static void eth_pic32mx_phy_link_cb(const struct device *pdev,
				    struct phy_link_state *state,
				    void *user_data)
{
	const struct device *dev = user_data;
	struct eth_pic32mx_data *data = dev->data;

	ARG_UNUSED(pdev);

	if (data->iface == NULL) {
		return;
	}
	net_eth_carrier_set(data->iface, state->is_up);
	if (state->is_up) {
		if (PHY_LINK_IS_SPEED_100M(state->speed)) {
			*eth_reg(dev, EMAC1SUPP_SET) = EMAC1SUPP_SPEEDRMII;
		} else {
			*eth_reg(dev, EMAC1SUPP_CLR) = EMAC1SUPP_SPEEDRMII;
		}
		if (PHY_LINK_IS_FULL_DUPLEX(state->speed)) {
			*eth_reg(dev, EMAC1CFG2_SET) = EMAC1CFG2_FULLDPLX;
			*eth_reg(dev, EMAC1IPGT_OFF) = EMAC1IPGT_FULLDPLX;
		} else {
			*eth_reg(dev, EMAC1CFG2_CLR) = EMAC1CFG2_FULLDPLX;
			*eth_reg(dev, EMAC1IPGT_OFF) = EMAC1IPGT_HALFDPLX;
		}
	}
}

static enum ethernet_hw_caps eth_pic32mx_caps(const struct device *dev,
					      struct net_if *iface)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);

	return ETHERNET_LINK_10BASE | ETHERNET_LINK_100BASE;
}

static int eth_pic32mx_set_config(const struct device *dev, struct net_if *iface,
				  enum ethernet_config_type type,
				  const struct ethernet_config *config)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(type);
	ARG_UNUSED(config);

	return -ENOTSUP;
}

static int eth_pic32mx_get_config(const struct device *dev, struct net_if *iface,
				  enum ethernet_config_type type,
				  struct ethernet_config *config)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(iface);
	ARG_UNUSED(type);
	ARG_UNUSED(config);

	return -ENOTSUP;
}

static const struct device *eth_pic32mx_get_phy(const struct device *dev,
					       struct net_if *iface)
{
	const struct eth_pic32mx_config *cfg = dev->config;

	ARG_UNUSED(iface);
	return cfg->phy;
}

static DEVICE_API(ethernet, eth_pic32mx_api) = {
	.iface_api.init = eth_pic32mx_iface_init,
	.get_capabilities = eth_pic32mx_caps,
	.set_config = eth_pic32mx_set_config,
	.get_config = eth_pic32mx_get_config,
	.get_phy = eth_pic32mx_get_phy,
	.send = eth_pic32mx_send,
};

static int eth_pic32mx_init(const struct device *dev)
{
	const struct eth_pic32mx_config *cfg = dev->config;
	struct eth_pic32mx_data *data = dev->data;
	uint32_t timeout;

	k_work_init(&data->rx_work, eth_pic32mx_rx_work);

	PIC32MX_REG(PIC32MX_IEC1CLR) = PIC32MX_ETH_IF;
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_ETH_IF;
	*eth_reg(dev, ETHIEN_OFF) = 0;
	*eth_reg(dev, ETHIRQ_OFF) = 0;

	/* DS61155A §35.4.10: disable controller, wait for ETHBUSY to clear. */
	*eth_reg(dev, ETHCON1_CLR) = ETHCON1_ON | ETHCON1_TXRTS | ETHCON1_RXEN;
	timeout = 100000;
	while ((*eth_reg(dev, ETHSTAT_OFF) & ETHSTAT_ETHBUSY) != 0U) {
		if (--timeout == 0U) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}
	*eth_reg(dev, ETHTXST_OFF) = 0;
	*eth_reg(dev, ETHRXST_OFF) = 0;
	*eth_reg(dev, EMAC1CFG1_SET) = EMAC1CFG1_SOFTRESET;
	*eth_reg(dev, EMAC1CFG1_CLR) = EMAC1CFG1_SOFTRESET;
	*eth_reg(dev, EMAC1SUPP_SET) = EMAC1SUPP_RESETRMII | EMAC1SUPP_SPEEDRMII;
	*eth_reg(dev, EMAC1SUPP_CLR) = EMAC1SUPP_RESETRMII;
	*eth_reg(dev, EMAC1MCFG_SET) = EMAC1MCFG_RESETMGMT;
	*eth_reg(dev, EMAC1MCFG_CLR) = EMAC1MCFG_RESETMGMT;
	*eth_reg(dev, EMAC1MCFG_OFF) = EMAC1MCFG_CLKSEL_DIV40;

	/* Factory-programmed station MAC address (little-endian words). */
	data->mac_addr[0] = (uint8_t)(*eth_reg(dev, EMAC1SA2_OFF) & 0xffU);
	data->mac_addr[1] = (uint8_t)((*eth_reg(dev, EMAC1SA2_OFF) >> 8) & 0xffU);
	data->mac_addr[2] = (uint8_t)(*eth_reg(dev, EMAC1SA1_OFF) & 0xffU);
	data->mac_addr[3] = (uint8_t)((*eth_reg(dev, EMAC1SA1_OFF) >> 8) & 0xffU);
	data->mac_addr[4] = (uint8_t)(*eth_reg(dev, EMAC1SA0_OFF) & 0xffU);
	data->mac_addr[5] = (uint8_t)((*eth_reg(dev, EMAC1SA0_OFF) >> 8) & 0xffU);

	*eth_reg(dev, ETHHT0_OFF) = 0;
	*eth_reg(dev, ETHHT1_OFF) = 0;
	*eth_reg(dev, ETHRXFC_OFF) = ETHRXFC_HTEN | ETHRXFC_CRCOKEN |
				     ETHRXFC_RUNTEN | ETHRXFC_UCEN | ETHRXFC_BCEN;
	*eth_reg(dev, ETHRXWM_OFF) = (4U << ETHRXWM_RXFWM_SHIFT);
	*eth_reg(dev, EMAC1CFG1_OFF) = EMAC1CFG1_RXENABLE;
	*eth_reg(dev, EMAC1CFG2_OFF) = EMAC1CFG2_PADENABLE | EMAC1CFG2_CRCENABLE |
				       EMAC1CFG2_FULLDPLX;
	*eth_reg(dev, EMAC1IPGT_OFF) = EMAC1IPGT_FULLDPLX;
	*eth_reg(dev, EMAC1MAXF_OFF) = RX_BUF_SIZE;

	/* TX descriptor ring (one entry, linked to itself). */
	data->tx_desc.control = 0;
	data->tx_desc.address = phys_addr(data->tx_buf);
	data->tx_desc.status1 = 0;
	data->tx_desc.status2 = 0;
	data->tx_desc.next = phys_addr(&data->tx_desc);

	/* RX descriptor ring, handed to the RX DMA before enabling RXEN. */
	for (uint32_t i = 0; i < RX_DESC_COUNT; i++) {
		struct eth_desc *desc = &data->rx_desc[i];

		desc->control = ED_NPV | ED_EOWN;
		desc->address = phys_addr(data->rx_buf[i]);
		desc->status1 = 0;
		desc->status2 = 0;
		desc->next = phys_addr(&data->rx_desc[(i + 1U) % RX_DESC_COUNT]);
	}
	data->rx_idx = 0;

	*eth_reg(dev, ETHTXST_OFF) = phys_addr(&data->tx_desc);
	*eth_reg(dev, ETHRXST_OFF) = phys_addr(&data->rx_desc[0]);
	*eth_reg(dev, ETHCON2_OFF) = ETHCON2_RXBUFSZ_1536;

	IRQ_CONNECT(ETH_IRQ, 0, eth_pic32mx_isr, DEVICE_DT_INST_GET(0), 0);
	PIC32MX_REG(PIC32MX_IPC12CLR) = PIC32MX_ETH_IP_MASK;
	PIC32MX_REG(PIC32MX_IPC12SET) = 2U << PIC32MX_ETH_IP_SHIFT;
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_ETH_IF;
	/* PIC32MX-FIX-4: also set ETHIEN_TXABORTIE (BIT(2), to be added to
	 * pic32mx_regs.h) so TX aborts release the semaphore; initialize
	 * tx_sem with k_sem_init(&data->tx_sem, 1, 1) earlier in this
	 * function.
	 */
	*eth_reg(dev, ETHIEN_SET) = ETHIEN_TXDONEIE | ETHIEN_PKTPENDIE;
	PIC32MX_REG(PIC32MX_IEC1SET) = PIC32MX_ETH_IF;
	*eth_reg(dev, ETHCON1_SET) = ETHCON1_ON | ETHCON1_RXEN;

	if (!device_is_ready(cfg->phy)) {
		LOG_ERR("PHY device not ready");
	}

	LOG_INF("PIC32MX Ethernet MAC ready (MAC %02x:%02x:%02x:%02x:%02x:%02x)",
		data->mac_addr[0], data->mac_addr[1], data->mac_addr[2],
		data->mac_addr[3], data->mac_addr[4], data->mac_addr[5]);
	return 0;
}

static struct eth_pic32mx_data eth_data;

static const struct eth_pic32mx_config eth_config = {
	.base = DT_INST_REG_ADDR(0),
	.phy = DEVICE_DT_GET(DT_INST_PHANDLE(0, phy_handle)),
};

ETH_NET_DEVICE_DT_INST_DEFINE(0, eth_pic32mx_init, NULL,
			      &eth_data, &eth_config,
			      CONFIG_ETH_INIT_PRIORITY, &eth_pic32mx_api,
			      RX_BUF_SIZE);
