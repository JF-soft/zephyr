/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX USB OTG full-speed device controller (DS60001156K §11).
 * Uses all-endpoint ping-pong buffer descriptors (PPB_ALL, 64 entries,
 * 512-byte aligned) with physical buffer addresses in U1BDTP1..3.
 */

#include "udc_common.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/drivers/usb/udc.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <pic32mx_regs.h>

LOG_MODULE_REGISTER(udc_pic32mx, CONFIG_UDC_DRIVER_LOG_LEVEL);

#define DT_DRV_COMPAT microchip_pic32mx_usbfs

#define PIC32MX_EP_COUNT       16U
#define PIC32MX_BD_COUNT       (PIC32MX_EP_COUNT * 4U)
#define PIC32MX_EP0_SIZE       64U
#define PIC32MX_BD_MAX_LEN     1023U
#define PIC32MX_PHYS_ADDR_MASK 0x1fffffffU

/* BDnSTAT (low word) + BDnCNT (high word), M-Stack usb_hal.h / DS61126 §16. */
#define PIC32MX_BD_UOWN        BIT(7)
#define PIC32MX_BD_DTS         BIT(6)
#define PIC32MX_BD_DTSEN       BIT(3)
#define PIC32MX_BD_BSTALL      BIT(2)
#define PIC32MX_BD_PID(stat)   (((stat) >> 2) & 0xFU)
#define PIC32MX_BD_LEN(stat)   (((stat) >> 16) & 0x3ffU)
#define PIC32MX_PID_OUT        0x1U
#define PIC32MX_PID_IN         0x9U
#define PIC32MX_PID_SETUP      0xDU

#define PIC32MX_U1_IE_BITS     (U1_URSTIF | U1_UERRIF | U1_TRNIF | \
				 U1_STALLIF | \
				 IF_ENABLED(CONFIG_UDC_ENABLE_SOF, \
					    (U1_SOFIF |)) 0U)

#define EVT_SETUP              BIT(0)
#define EVT_XFER_FINISHED      BIT(1)

#ifdef CONFIG_UDC_MCHP_PIC32MX_DEBUG_LEDS
#define PIC32MX_DBG_LED1       BIT(0) /* RD0 */
#define PIC32MX_DBG_LED2       BIT(1) /* RD1 */
#define PIC32MX_DBG_LED3       BIT(2) /* RD2 */
static void pic32mx_dbg_leds_init(void)
{
	PIC32MX_REG(PIC32MX_TRISDCLR) =
		PIC32MX_DBG_LED1 | PIC32MX_DBG_LED2 | PIC32MX_DBG_LED3;
	PIC32MX_REG(PIC32MX_LATDCLR) =
		PIC32MX_DBG_LED1 | PIC32MX_DBG_LED2 | PIC32MX_DBG_LED3;
}
#define PIC32MX_DBG_LED_SET(mask) PIC32MX_REG(PIC32MX_LATDSET) = (mask)
#define PIC32MX_DBG_LED_TOGGLE(mask) PIC32MX_REG(PIC32MX_LATDINV) = (mask)
#else
#define pic32mx_dbg_leds_init() do { } while (0)
#define PIC32MX_DBG_LED_SET(mask) do { } while (0)
#define PIC32MX_DBG_LED_TOGGLE(mask) do { } while (0)
#endif

struct pic32mx_bd {
	uint32_t stat_cnt;
	uint32_t addr;
} __packed;

struct udc_pic32mx_config {
	uint32_t num_bidir_endpoints;
	struct udc_ep_config *ep_cfg_in;
	struct udc_ep_config *ep_cfg_out;
};

struct udc_pic32mx_data {
	__aligned(512) struct pic32mx_bd bdt[PIC32MX_BD_COUNT];
	k_thread_stack_t *thread_stack;
	struct k_thread thread_data;
	struct k_event events;
	atomic_t xfer_finished;
	uint32_t odd;
	uint8_t ep0_buf[PIC32MX_EP0_SIZE];
	struct usb_setup_packet setup;
	bool setup_valid;
};

static inline uint32_t pic32mx_ep_reg(uint8_t ep_idx)
{
	return PIC32MX_U1EP0 + ((uint32_t)ep_idx * PIC32MX_U1EP_STRIDE);
}

static inline struct pic32mx_bd *pic32mx_bd_get(const struct device *dev,
						const uint8_t ep,
						const bool odd)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);
	uint8_t idx = USB_EP_GET_IDX(ep);
	uint32_t bd_idx = ((uint32_t)idx * 4U) +
			  (USB_EP_DIR_IS_IN(ep) ? 2U : 0U) + (odd ? 1U : 0U);

	return &priv->bdt[bd_idx];
}

static inline bool pic32mx_bd_is_busy(const struct pic32mx_bd *bd)
{
	return (bd->stat_cnt & PIC32MX_BD_UOWN) != 0U;
}

static inline uint32_t pic32mx_phys(const void *ptr)
{
	return (uint32_t)(uintptr_t)ptr & PIC32MX_PHYS_ADDR_MASK;
}

static void pic32mx_bd_set(struct pic32mx_bd *bd, uint16_t len,
			   const void *buf, bool data1, bool stall)
{
	uint32_t flags = PIC32MX_BD_DTSEN;

	if (data1) {
		flags |= PIC32MX_BD_DTS;
	}
	if (stall) {
		flags |= PIC32MX_BD_BSTALL;
	}
	bd->stat_cnt = ((uint32_t)len << 16) | flags;
	bd->addr = pic32mx_phys(buf);
	compiler_barrier();
	bd->stat_cnt |= PIC32MX_BD_UOWN;
}

static void pic32mx_bd_arm_setup(struct pic32mx_bd *bd, const void *buf)
{
	bd->stat_cnt = (8U << 16);
	bd->addr = pic32mx_phys(buf);
	compiler_barrier();
	bd->stat_cnt |= PIC32MX_BD_UOWN;
}

static void pic32mx_bd_release(struct pic32mx_bd *bd)
{
	bd->stat_cnt = 0U;
	bd->addr = 0U;
}

static inline uint8_t pic32mx_ep_to_bnum(const uint8_t ep)
{
	if (USB_EP_DIR_IS_IN(ep)) {
		return 16U + USB_EP_GET_IDX(ep);
	}
	return USB_EP_GET_IDX(ep);
}

static uint8_t pic32mx_pull_ep(uint32_t *const bitmap)
{
	unsigned int bit = find_lsb_set(*bitmap) - 1U;

	*bitmap &= ~BIT(bit);
	if (bit >= 16U) {
		return USB_EP_DIR_IN | (bit - 16U);
	}
	return USB_EP_DIR_OUT | bit;
}

static void pic32mx_xfer_submit(const struct device *dev,
				struct udc_ep_config *const cfg,
				const bool odd)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);
	struct net_buf *buf = udc_buf_peek(cfg);
	struct pic32mx_bd *bd;
	uint16_t len;
	void *data;

	if (buf == NULL || cfg->stat.halted) {
		return;
	}
	bd = pic32mx_bd_get(dev, cfg->addr, odd);
	if (pic32mx_bd_is_busy(bd)) {
		return;
	}
	if (USB_EP_DIR_IS_IN(cfg->addr)) {
		len = MIN(buf->len, udc_mps_ep_size(cfg));
		data = net_buf_pull_mem(buf, len);
		if ((len == 0U) && udc_ep_buf_has_zlp(buf)) {
			udc_ep_buf_clear_zlp(buf);
		}
	} else {
		len = MIN(net_buf_tailroom(buf), udc_mps_ep_size(cfg));
		data = net_buf_tail(buf);
	}
	pic32mx_bd_set(bd, len, data, cfg->stat.data1, false);
	cfg->stat.data1 = !cfg->stat.data1;
	WRITE_BIT(priv->odd, pic32mx_ep_to_bnum(cfg->addr), !odd);
	udc_ep_set_busy(cfg, true);
	LOG_DBG("submit ep 0x%02x odd %u len %u", cfg->addr, odd, len);
}

static int pic32mx_xfer_next(const struct device *dev,
			     struct udc_ep_config *const cfg)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);
	bool odd = (priv->odd & BIT(pic32mx_ep_to_bnum(cfg->addr))) != 0U;
	struct pic32mx_bd *bd = pic32mx_bd_get(dev, cfg->addr, odd);

	if (pic32mx_bd_is_busy(bd)) {
		return -EBUSY;
	}
	if (udc_buf_peek(cfg) == NULL) {
		return -ENODATA;
	}
	pic32mx_xfer_submit(dev, cfg, odd);
	return 0;
}

static void pic32mx_xfer_finished_submit(const struct device *dev,
					 const uint8_t ep)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);

	atomic_set_bit(&priv->xfer_finished, pic32mx_ep_to_bnum(ep));
	k_event_post(&priv->events, EVT_XFER_FINISHED);
}

static void pic32mx_reset_bdt(const struct device *dev)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);

	memset(priv->bdt, 0, sizeof(priv->bdt));
	priv->odd = 0U;
	priv->setup_valid = false;

	/* Arm both EP0 OUT BDs to receive 8-byte SETUP packets. */
	pic32mx_bd_arm_setup(pic32mx_bd_get(dev, USB_CONTROL_EP_OUT, false),
			     priv->ep0_buf);
	pic32mx_bd_arm_setup(pic32mx_bd_get(dev, USB_CONTROL_EP_OUT, true),
			     priv->ep0_buf);
}

static void pic32mx_isr(const void *arg)
{
	const struct device *dev = arg;
	struct udc_pic32mx_data *priv = udc_get_private(dev);
	uint32_t ir = PIC32MX_REG(PIC32MX_U1IR);
	uint32_t clear = 0U;

	if (ir & U1_URSTIF) {
		clear |= U1_URSTIF;
		PIC32MX_DBG_LED_TOGGLE(PIC32MX_DBG_LED3);
		for (uint8_t i = 0U; i < PIC32MX_EP_COUNT; i++) {
			PIC32MX_REG(pic32mx_ep_reg(i)) = 0U;
		}
		PIC32MX_REG(PIC32MX_U1CON) &= ~U1_PKTDIS;
		PIC32MX_REG(PIC32MX_U1ADDR) = 0U;
		for (uint8_t i = 0U; i < 4U; i++) {
			PIC32MX_REG(PIC32MX_U1IRCLR) = U1_TRNIF;
		}
		pic32mx_reset_bdt(dev);
		udc_submit_event(dev, UDC_EVT_RESET, 0);
	}

	if (ir & U1_UERRIF) {
		uint32_t eir = PIC32MX_REG(PIC32MX_U1EIR);

		clear |= U1_UERRIF;
		PIC32MX_REG(PIC32MX_U1EIRCLR) = eir & 0xffU;
		LOG_DBG("USB error 0x%02x", eir);
		udc_submit_event(dev, UDC_EVT_ERROR, eir);
	}

	if (ir & U1_STALLIF) {
		clear |= U1_STALLIF;
		LOG_DBG("STALL handshake");
	}

	if (ir & U1_TRNIF) {
		clear |= U1_TRNIF;
		while ((PIC32MX_REG(PIC32MX_U1IR) & U1_TRNIF) != 0U) {
			uint32_t stat = PIC32MX_REG(PIC32MX_U1STAT);
			uint8_t ep_idx = (stat >> 4) & 0xfU;
			bool odd = (stat & BIT(2)) != 0U;
			uint8_t ep = (stat & BIT(3)) ?
				     (USB_EP_DIR_IN | ep_idx) :
				     (USB_EP_DIR_OUT | ep_idx);
			struct pic32mx_bd *bd = pic32mx_bd_get(dev, ep, odd);
			uint8_t pid = PIC32MX_BD_PID(bd->stat_cnt);
			uint16_t len = PIC32MX_BD_LEN(bd->stat_cnt);
			struct udc_ep_config *cfg;
			struct net_buf *buf;

			cfg = udc_get_ep_cfg(dev, ep);
			if (cfg == NULL) {
				PIC32MX_REG(PIC32MX_U1IRCLR) = U1_TRNIF;
				break;
			}

			if (pid == PIC32MX_PID_SETUP) {
				PIC32MX_DBG_LED_TOGGLE(PIC32MX_DBG_LED3);
				priv->setup_valid =
					(len == sizeof(priv->setup));
				if (priv->setup_valid) {
					memcpy(&priv->setup, priv->ep0_buf,
					       sizeof(priv->setup));
				}
				pic32mx_bd_arm_setup(bd, priv->ep0_buf);
				k_event_post(&priv->events, EVT_SETUP);
			} else if ((pid == PIC32MX_PID_OUT) ||
				   (pid == PIC32MX_PID_IN)) {
				buf = udc_buf_peek(cfg);
				if (buf != NULL) {
					if (pid == PIC32MX_PID_OUT) {
						net_buf_add(buf, len);
					} else {
						net_buf_pull(buf, len);
					}
					pic32mx_bd_release(bd);
					pic32mx_xfer_finished_submit(dev, ep);
				} else {
					pic32mx_bd_release(bd);
					udc_submit_event(dev, UDC_EVT_ERROR,
							 -ENOBUFS);
				}
			} else {
				pic32mx_bd_release(bd);
				udc_submit_event(dev, UDC_EVT_ERROR, -EIO);
			}
			/* TRNIF=1 clears the flag and advances STAT FIFO. */
			PIC32MX_REG(PIC32MX_U1IRCLR) = U1_TRNIF;
		}
	}

	if (ir & U1_IDLEIF) {
		clear |= U1_IDLEIF;
		udc_set_suspended(dev, true);
		udc_submit_event(dev, UDC_EVT_SUSPEND, 0);
	}

	if (ir & U1_RESUMEIF) {
		clear |= U1_RESUMEIF;
		udc_set_suspended(dev, false);
		udc_submit_event(dev, UDC_EVT_RESUME, 0);
	}

	if (ir & U1_SOFIF) {
		clear |= U1_SOFIF;
		if (IS_ENABLED(CONFIG_UDC_ENABLE_SOF)) {
			udc_submit_sof_event(dev);
		}
	}

	/* U1IR must be cleared before IFS1 (errata 43 / flash wait states). */
	if (clear != 0U) {
		PIC32MX_REG(PIC32MX_U1IRCLR) = clear & 0xffU;
	}
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_USB_IF;
}

static void pic32mx_thread(void *arg, void *unused1, void *unused2)
{
	const struct device *dev = arg;
	struct udc_pic32mx_data *priv = udc_get_private(dev);

	ARG_UNUSED(unused1);
	ARG_UNUSED(unused2);

	for (;;) {
		uint32_t evt = k_event_wait(&priv->events,
					    EVT_SETUP | EVT_XFER_FINISHED,
					    false, K_FOREVER);

		udc_lock_internal(dev, K_FOREVER);
		if (evt & EVT_SETUP) {
			k_event_clear(&priv->events, EVT_SETUP);
			udc_setup_received(dev, priv->setup_valid ?
					   &priv->setup : NULL);
		}
		if (evt & EVT_XFER_FINISHED) {
			uint32_t eps;

			k_event_clear(&priv->events, EVT_XFER_FINISHED);
			eps = atomic_clear(&priv->xfer_finished);
			while (eps) {
				uint8_t ep = pic32mx_pull_ep(&eps);
				struct udc_ep_config *cfg;

				cfg = udc_get_ep_cfg(dev, ep);
				struct net_buf *buf = udc_buf_get(cfg);

				if (buf != NULL) {
					udc_submit_ep_event(dev, buf, 0);
				}
				udc_ep_set_busy(cfg, false);
				if (ep != USB_CONTROL_EP_OUT &&
				    ep != USB_CONTROL_EP_IN) {
					(void)pic32mx_xfer_next(dev, cfg);
				}
			}
		}
		udc_unlock_internal(dev);
	}
}

static enum udc_bus_speed pic32mx_device_speed(const struct device *dev)
{
	ARG_UNUSED(dev);
	return UDC_BUS_SPEED_FS;
}

static int pic32mx_init(const struct device *dev)
{
	struct udc_pic32mx_data *priv = udc_get_private(dev);
	uint32_t bdt_phys = pic32mx_phys(priv->bdt);

	if ((PIC32MX_REG(PIC32MX_DEVCFG2) & PIC32MX_DEVCFG2_UPLLEN) != 0U) {
		LOG_ERR("DEVCFG2.UPLLEN is disabled; USB will not enumerate");
		return -ENODEV;
	}

	PIC32MX_REG(PIC32MX_U1IE) = 0U;
	PIC32MX_REG(PIC32MX_U1EIE) = 0U;
	PIC32MX_REG(PIC32MX_U1CON) = 0U;

	pic32mx_reset_bdt(dev);
	PIC32MX_REG(PIC32MX_U1BDTP1) = (bdt_phys >> 1) & 0x7fU;
	PIC32MX_REG(PIC32MX_U1BDTP2) = (bdt_phys >> 8) & 0xffU;
	PIC32MX_REG(PIC32MX_U1BDTP3) = (bdt_phys >> 16) & 0xffU;

	for (uint8_t i = 0U; i < PIC32MX_EP_COUNT; i++) {
		PIC32MX_REG(pic32mx_ep_reg(i)) = 0U;
	}
	PIC32MX_REG(PIC32MX_U1IRCLR) = 0xffU;
	PIC32MX_REG(PIC32MX_U1EIRCLR) = 0xffU;
	/* Flush stale STAT FIFO entries (M-Stack usb_init sequence). */
	for (uint8_t i = 0U; i < 4U; i++) {
		PIC32MX_REG(PIC32MX_U1IRCLR) = U1_TRNIF;
	}
	PIC32MX_REG(PIC32MX_U1OTGCON) = 0U; /* hardware-controlled pull-up */
	PIC32MX_REG(PIC32MX_U1IESET) = PIC32MX_U1_IE_BITS;
	PIC32MX_REG(PIC32MX_U1CON) = U1_USBEN;

	IRQ_CONNECT(DT_IRQN(DT_DRV_INST(0)),
		    DT_IRQ_BY_IDX(DT_DRV_INST(0), 0, priority),
		    pic32mx_isr, DEVICE_DT_INST_GET(0), 0);
	irq_enable(DT_IRQN(DT_DRV_INST(0)));

	if (udc_ep_enable_internal(dev, USB_CONTROL_EP_OUT,
				   USB_EP_TYPE_CONTROL, PIC32MX_EP0_SIZE, 0) ||
	    udc_ep_enable_internal(dev, USB_CONTROL_EP_IN,
				   USB_EP_TYPE_CONTROL, PIC32MX_EP0_SIZE, 0)) {
		LOG_ERR("Failed to enable control endpoints");
		return -EIO;
	}

	pic32mx_dbg_leds_init();
	PIC32MX_DBG_LED_SET(PIC32MX_DBG_LED1);
	LOG_INF("PIC32MX USB FS UDC initialized (BDT phys 0x%08x)", bdt_phys);
	return 0;
}

static int pic32mx_enable(const struct device *dev)
{
	ARG_UNUSED(dev);
	/* U1PWRC.USBPWR (DS60001156K Register 11-5). */
	PIC32MX_REG(PIC32MX_U1PWRC) |= BIT(0);
	PIC32MX_DBG_LED_SET(PIC32MX_DBG_LED2);
	return 0;
}

static int pic32mx_disable(const struct device *dev)
{
	ARG_UNUSED(dev);
	PIC32MX_REG(PIC32MX_U1PWRC) &= ~BIT(0);
	return 0;
}

static int pic32mx_shutdown(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOSYS;
}

static int pic32mx_set_address(const struct device *dev, const uint8_t addr)
{
	ARG_UNUSED(dev);
	PIC32MX_REG(PIC32MX_U1ADDR) = addr & 0x7fU;
	return 0;
}

static int pic32mx_host_wakeup(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOTSUP;
}

static int pic32mx_ep_enable(const struct device *dev,
			     struct udc_ep_config *const cfg)
{
	uint8_t idx = USB_EP_GET_IDX(cfg->addr);
	uint32_t reg = pic32mx_ep_reg(idx);
	uint32_t val = U1_EPHSHK;

	if ((cfg->attributes & USB_EP_TRANSFER_TYPE_MASK) !=
	    USB_EP_TYPE_CONTROL) {
		val |= U1_EPCONDIS;
	}
	if (USB_EP_DIR_IS_IN(cfg->addr)) {
		val |= U1_EPTXEN;
	} else {
		val |= U1_EPRXEN;
	}
	/* U1EPn is shared by IN and OUT of the same endpoint number. */
	PIC32MX_REG(reg) |= val;
	return 0;
}

static int pic32mx_ep_disable(const struct device *dev,
			      struct udc_ep_config *const cfg)
{
	uint8_t idx = USB_EP_GET_IDX(cfg->addr);

	PIC32MX_REG(pic32mx_ep_reg(idx)) = 0U;
	pic32mx_bd_release(pic32mx_bd_get(dev, cfg->addr, false));
	pic32mx_bd_release(pic32mx_bd_get(dev, cfg->addr, true));
	return 0;
}

static int pic32mx_ep_set_halt(const struct device *dev,
			       struct udc_ep_config *const cfg)
{
	uint8_t idx = USB_EP_GET_IDX(cfg->addr);

	PIC32MX_REG(pic32mx_ep_reg(idx)) |= U1_EPSTALL;
	return 0;
}

static int pic32mx_ep_clear_halt(const struct device *dev,
				 struct udc_ep_config *const cfg)
{
	uint8_t idx = USB_EP_GET_IDX(cfg->addr);

	PIC32MX_REG(pic32mx_ep_reg(idx)) &= ~U1_EPSTALL;
	return 0;
}

static int pic32mx_ep_enqueue(const struct device *dev,
			      struct udc_ep_config *const cfg,
			      struct net_buf *const buf)
{
	udc_buf_put(cfg, buf);
	if (cfg->stat.halted) {
		return 0;
	}
	return pic32mx_xfer_next(dev, cfg);
}

static int pic32mx_ep_dequeue(const struct device *dev,
			      struct udc_ep_config *const cfg)
{
	uint8_t idx = USB_EP_GET_IDX(cfg->addr);

	PIC32MX_REG(pic32mx_ep_reg(idx)) &= ~U1_EPSTALL;
	pic32mx_bd_release(pic32mx_bd_get(dev, cfg->addr, false));
	pic32mx_bd_release(pic32mx_bd_get(dev, cfg->addr, true));
	udc_ep_cancel_queued(dev, cfg);
	udc_ep_set_busy(cfg, false);
	return 0;
}

static void pic32mx_lock(const struct device *dev)
{
	(void)udc_lock_internal(dev, K_FOREVER);
}

static void pic32mx_unlock(const struct device *dev)
{
	(void)udc_unlock_internal(dev);
}

static const struct udc_api udc_pic32mx_api = {
	.device_speed = pic32mx_device_speed,
	.init = pic32mx_init,
	.enable = pic32mx_enable,
	.disable = pic32mx_disable,
	.shutdown = pic32mx_shutdown,
	.set_address = pic32mx_set_address,
	.host_wakeup = pic32mx_host_wakeup,
	.ep_enable = pic32mx_ep_enable,
	.ep_disable = pic32mx_ep_disable,
	.ep_set_halt = pic32mx_ep_set_halt,
	.ep_clear_halt = pic32mx_ep_clear_halt,
	.ep_enqueue = pic32mx_ep_enqueue,
	.ep_dequeue = pic32mx_ep_dequeue,
	.lock = pic32mx_lock,
	.unlock = pic32mx_unlock,
};

static int pic32mx_driver_preinit(const struct device *dev)
{
	const struct udc_pic32mx_config *cfg = dev->config;
	struct udc_data *data = dev->data;
	struct udc_pic32mx_data *priv = data->priv;
	int err;

	k_mutex_init(&data->mutex);
	k_event_init(&priv->events);
	atomic_clear(&priv->xfer_finished);

	for (uint8_t i = 0U; i < cfg->num_bidir_endpoints; i++) {
		cfg->ep_cfg_out[i].caps.out = 1U;
		cfg->ep_cfg_out[i].caps.control = (i == 0U) ? 1U : 0U;
		cfg->ep_cfg_out[i].caps.bulk = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_out[i].caps.interrupt = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_out[i].caps.iso = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_out[i].caps.mps = (i == 0U) ?
			PIC32MX_EP0_SIZE : PIC32MX_BD_MAX_LEN;
		cfg->ep_cfg_out[i].addr = USB_EP_DIR_OUT | i;
		err = udc_register_ep(dev, &cfg->ep_cfg_out[i]);
		if (err != 0) {
			return err;
		}

		cfg->ep_cfg_in[i].caps.in = 1U;
		cfg->ep_cfg_in[i].caps.control = (i == 0U) ? 1U : 0U;
		cfg->ep_cfg_in[i].caps.bulk = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_in[i].caps.interrupt = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_in[i].caps.iso = (i != 0U) ? 1U : 0U;
		cfg->ep_cfg_in[i].caps.mps = (i == 0U) ?
			PIC32MX_EP0_SIZE : PIC32MX_BD_MAX_LEN;
		cfg->ep_cfg_in[i].addr = USB_EP_DIR_IN | i;
		err = udc_register_ep(dev, &cfg->ep_cfg_in[i]);
		if (err != 0) {
			return err;
		}
	}

	data->caps.mps0 = UDC_MPS0_64;
	data->caps.rwup = 0U;

	k_thread_create(&priv->thread_data,
			priv->thread_stack,
			K_KERNEL_STACK_SIZEOF(priv->thread_stack),
			pic32mx_thread, (void *)dev, NULL, NULL,
			CONFIG_UDC_MCHP_PIC32MX_THREAD_PRIORITY, 0,
			K_NO_WAIT);
	k_thread_name_set(&priv->thread_data, "udc_pic32mx");

	return 0;
}

#define UDC_PIC32MX_INIT(inst) \
	static struct udc_ep_config \
		ep_cfg_out_##inst[DT_INST_PROP(inst, num_bidir_endpoints)]; \
	static struct udc_ep_config \
		ep_cfg_in_##inst[DT_INST_PROP(inst, num_bidir_endpoints)]; \
	static K_KERNEL_STACK_DEFINE(thread_stack_##inst, \
				     CONFIG_UDC_MCHP_PIC32MX_STACK_SIZE); \
	static struct udc_pic32mx_config udc_pic32mx_cfg_##inst = { \
		.num_bidir_endpoints = DT_INST_PROP(inst, num_bidir_endpoints),\
		.ep_cfg_in = ep_cfg_in_##inst, \
		.ep_cfg_out = ep_cfg_out_##inst, \
	}; \
	static struct udc_pic32mx_data udc_priv_##inst = { \
		.thread_stack = thread_stack_##inst, \
	}; \
	static struct udc_data udc_data_##inst = { \
		.mutex = Z_MUTEX_INITIALIZER(udc_data_##inst.mutex), \
		.priv = &udc_priv_##inst, \
	}; \
	DEVICE_DT_INST_DEFINE(inst, pic32mx_driver_preinit, NULL, \
			      &udc_data_##inst, &udc_pic32mx_cfg_##inst, \
			      POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE,\
			      &udc_pic32mx_api);

DT_INST_FOREACH_STATUS_OKAY(UDC_PIC32MX_INIT)
