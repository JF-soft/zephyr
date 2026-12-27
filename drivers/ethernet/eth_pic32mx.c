/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX795F512L Ethernet MAC driver (RMII, DP83848C on DM320004).
 * Register and descriptor facts: DS61155A sections 35.4.9 and 35.4.10.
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

#define LOG_MODULE_NAME eth_pic32mx
#define LOG_LEVEL       CONFIG_ETHERNET_LOG_LEVEL
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(LOG_MODULE_NAME);

#define ETH_IRQ       48
#define ETH_IRQ_BIT   BIT(28) /* IFS1<28> / IEC1<28> */
#define IFS1CLR       (*(volatile uint32_t *)0xBF881044)
#define IEC1CLR       (*(volatile uint32_t *)0xBF881068)
#define IEC1SET       (*(volatile uint32_t *)0xBF881068)
#define IPC12CLR      (*(volatile uint32_t *)0xBF8810B4)
#define IPC12SET      (*(volatile uint32_t *)0xBF8810B8)

/* Register offsets from ETHCON1 (0xBF889000) */
#define ETHCON1_OFF   0x000
#define ETHCON1_CLR   0x004
#define ETHCON1_SET   0x008
#define ETHCON1_ON    BIT(15)
#define ETHCON1_TXRTS BIT(9)
#define ETHCON1_RXEN  BIT(8)
#define ETHCON1_BUFCDEC BIT(0)

#define ETHCON2_OFF   0x010
#define ETHCON2_RXBUFSZ 0x60 /* 1536 bytes in 16-byte increments */

#define ETHTXST_OFF   0x020
#define ETHRXST_OFF   0x030

#define ETHIEN_OFF    0x0C0
#define ETHIEN_CLR    0x0C4
#define ETHIEN_SET    0x0C8
#define ETHIEN_TXDONEIE BIT(3)
#define ETHIEN_PKTPENDIE BIT(6)

#define ETHIRQ_OFF    0x0D0
#define ETHIRQ_CLR    0x0D4
#define ETHIRQ_TXDONE BIT(3)
#define ETHIRQ_PKTPEND BIT(1)

#define ETHSTAT_OFF   0x0E0

#define EMAC1CFG1_OFF 0x200
#define EMAC1CFG1_SET 0x208
#define EMAC1CFG1_CLR 0x204
#define EMAC1CFG1_SOFTRESET BIT(15)
#define EMAC1CFG1_RXENABLE  BIT(0)

#define EMAC1CFG2_OFF 0x210
#define EMAC1CFG2_CLR 0x214
#define EMAC1CFG2_SET 0x218
#define EMAC1CFG2_PADENABLE BIT(11)
#define EMAC1CFG2_CRCENABLE BIT(10)
#define EMAC1CFG2_FULLDPLX  BIT(1)

#define EMAC1MAXF_OFF 0x250
#define EMAC1IPGT_OFF 0x2100
#define EMAC1SUPP_OFF 0x260
#define EMAC1SUPP_SET 0x268
#define EMAC1SUPP_CLR 0x264
#define EMAC1SUPP_RESETRMII BIT(11)
#define EMAC1SUPP_SPEEDRMII BIT(8)

#define EMAC1MCFG_OFF 0x280
#define EMAC1MCFG_SET 0x288
#define EMAC1MCFG_CLR 0x284
#define EMAC1MCFG_RESETMGMT BIT(15)
#define EMAC1MCFG_CLKSEL_DIV40 (8 << 2)

#define EMAC1SA0_OFF  0x300
#define EMAC1SA1_OFF  0x310
#define EMAC1SA2_OFF  0x320

#define ETHRXFC_OFF   0x140
#define ETHRXFC_HTEN   BIT(0)
#define ETHRXFC_CRCOKEN BIT(2)
#define ETHRXFC_RUNTEN BIT(5)
#define ETHRXFC_UCEN   BIT(6)
#define ETHRXFC_BCEN   BIT(8)
#define ETHHT0_OFF    0x120
#define ETHHT1_OFF    0x130

#define ED_SOP        BIT(31)
#define ED_EOP        BIT(30)
#define ED_BYTE_COUNT (0x7ffU << 16)
#define ED_NPV        BIT(8)
#define ED_EOWN       BIT(7)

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
	struct eth_desc tx_desc __aligned(16);
	uint8_t tx_buf[TX_BUF_SIZE] __aligned(16);
	struct eth_desc rx_desc[RX_DESC_COUNT] __aligned(16);
	uint8_t rx_buf[RX_DESC_COUNT][RX_BUF_SIZE] __aligned(16);
	uint32_t rx_idx;
	bool link_up;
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
	if ((irq & ETHIRQ_TXDONE) != 0U) {
		*eth_reg(dev, ETHIRQ_CLR) = ETHIRQ_TXDONE;
	}
	if ((irq & ETHIRQ_PKTPEND) != 0U) {
		*eth_reg(dev, ETHIEN_CLR) = ETHIEN_PKTPENDIE;
		k_work_submit(&data->rx_work);
	}
	IFS1CLR = ETH_IRQ_BIT;
}

static void eth_pic32mx_rx_work(struct k_work *work)
{
	struct eth_pic32mx_data *data = CONTAINER_OF(work, struct eth_pic32mx_data, rx_work);
	const struct device *dev = DEVICE_DT_INST_GET(0);

	for (;;) {
		struct eth_desc *desc = &data->rx_desc[data->rx_idx];
		uint32_t ctrl = desc->control;
		uint16_t len;
		struct net_pkt *pkt;
		int ret;

		if ((ctrl & ED_EOWN) != 0U) {
			break;
		}
		len = (uint16_t)((ctrl & ED_BYTE_COUNT) >> 16);
		if (len == 0U || len > RX_BUF_SIZE) {
			LOG_ERR("Invalid RX length %u", len);
			break;
		}

		pkt = net_pkt_alloc_with_buffer(data->iface, len, AF_UNSPEC, 0, K_NO_WAIT);
		if (pkt == NULL) {
			LOG_ERR("No RX packet buffer");
			break;
		}
		ret = net_pkt_write(pkt, kva1(desc->address), len);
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

		/* Return descriptor and buffer to the RX DMA. */
		desc->next = phys_addr(&data->rx_desc[(data->rx_idx + 1U) % RX_DESC_COUNT]);
		desc->control = ED_NPV | ED_EOWN;
		*eth_reg(dev, ETHCON1_SET) = ETHCON1_BUFCDEC;
		data->rx_idx = (data->rx_idx + 1U) % RX_DESC_COUNT;
	}

	*eth_reg(dev, ETHIEN_SET) = ETHIEN_PKTPENDIE;
	IFS1CLR = ETH_IRQ_BIT;
}

static int eth_pic32mx_send(const struct device *dev, struct net_pkt *pkt)
{
	struct eth_pic32mx_data *data = dev->data;
	struct net_buf *frag;
	size_t len = 0;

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
	/* Set EOWN last to avoid a race with the TX DMA. */
	data->tx_desc.control = ED_SOP | ED_EOP | ED_NPV |
				((uint32_t)len << 16) | ED_EOWN;
	*eth_reg(dev, ETHCON1_SET) = ETHCON1_TXRTS;
	return 0;
}

static void eth_pic32mx_iface_init(struct net_if *iface)
{
	const struct device *dev = net_if_get_device(iface);
	struct eth_pic32mx_data *data = dev->data;

	data->iface = iface;
	net_if_set_link_addr(iface, data->mac_addr, sizeof(data->mac_addr),
			     NET_LINK_ETHERNET);
	ethernet_init(iface);
	net_if_carrier_off(iface);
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
			*eth_reg(dev, EMAC1IPGT_OFF) = 0x15;
		} else {
			*eth_reg(dev, EMAC1CFG2_CLR) = EMAC1CFG2_FULLDPLX;
			*eth_reg(dev, EMAC1IPGT_OFF) = 0x12;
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

	IEC1CLR = ETH_IRQ_BIT;
	IFS1CLR = ETH_IRQ_BIT;
	*eth_reg(dev, ETHIEN_OFF) = 0;
	*eth_reg(dev, ETHIRQ_OFF) = 0;

	/* DS61155A §35.4.10: disable controller, wait for ETHBUSY to clear. */
	*eth_reg(dev, ETHCON1_CLR) = ETHCON1_ON | ETHCON1_TXRTS | ETHCON1_RXEN;
	timeout = 100000;
	while ((*eth_reg(dev, ETHSTAT_OFF) & BIT(7)) != 0U) {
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
	*eth_reg(dev, EMAC1CFG1_OFF) = EMAC1CFG1_RXENABLE;
	*eth_reg(dev, EMAC1CFG2_OFF) = EMAC1CFG2_PADENABLE | EMAC1CFG2_CRCENABLE |
				       EMAC1CFG2_FULLDPLX;
	*eth_reg(dev, EMAC1IPGT_OFF) = 0x15;
	*eth_reg(dev, EMAC1MAXF_OFF) = RX_BUF_SIZE;

	/* TX descriptor ring (one entry, linked to itself). */
	data->tx_desc.control = 0;
	data->tx_desc.address = phys_addr(data->tx_buf);
	data->tx_desc.status1 = 0;
	data->tx_desc.status2 = 0;
	data->tx_desc.next = phys_addr(&data->tx_desc);

	/* RX descriptor ring. */
	for (uint32_t i = 0; i < RX_DESC_COUNT; i++) {
		struct eth_desc *desc = &data->rx_desc[i];

		desc->control = 0;
		desc->address = phys_addr(data->rx_buf[i]);
		desc->status1 = 0;
		desc->status2 = 0;
		desc->next = phys_addr(&data->rx_desc[(i + 1U) % RX_DESC_COUNT]);
	}
	data->rx_idx = 0;

	*eth_reg(dev, ETHTXST_OFF) = phys_addr(&data->tx_desc);
	*eth_reg(dev, ETHRXST_OFF) = phys_addr(&data->rx_desc[0]);
	*eth_reg(dev, ETHCON2_OFF) = ETHCON2_RXBUFSZ;

	IRQ_CONNECT(ETH_IRQ, 0, eth_pic32mx_isr, DEVICE_DT_INST_GET(0), 0);
	IPC12CLR = 0x1C;
	IPC12SET = 2 << 2; /* ETHIP = 2 */
	IFS1CLR = ETH_IRQ_BIT;
	*eth_reg(dev, ETHIEN_SET) = ETHIEN_TXDONEIE | ETHIEN_PKTPENDIE;
	IEC1SET = ETH_IRQ_BIT;
	*eth_reg(dev, ETHCON1_SET) = ETHCON1_ON | ETHCON1_RXEN;

	if (device_is_ready(cfg->phy)) {
		phy_link_callback_set(cfg->phy, eth_pic32mx_phy_link_cb, (void *)dev);
	} else {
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
