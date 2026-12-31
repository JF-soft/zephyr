/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX Type B timers (Timer2..Timer5) counter driver. Timer1 is reserved
 * for the periodic system clock. Register facts: DS60001156K Sections 7, 14.
 */

#define DT_DRV_COMPAT microchip_pic32mx_timer25

#include <errno.h>

#include <zephyr/drivers/counter.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include <pic32mx_regs.h>

#define PIC32MX_TIMER25_TMR_OFFSET 0x10U
#define PIC32MX_TIMER25_PR_OFFSET  0x20U
#define PIC32MX_TIMER25_CON_CLR    0x4U
#define PIC32MX_TIMER25_CON_SET    0x8U
#define PIC32MX_TIMER25_MAX_TOP    0xFFFFU

/* IPC2..IPC5 hold the first 8-bit priority/subpriority field of T2..T5. */
#define PIC32MX_IPC_FOR_IRQ(irq) \
	(PIC32MX_IPC1 + (((irq) / 4U) - 1U) * 0x10U)

struct mchp_pic32mx_timer25_config {
	uint32_t con;
	uint32_t tmr;
	uint32_t pr;
	uint32_t ifs_clr;
	uint32_t iec_set;
	uint32_t iec_clr;
	uint32_t ipc_clr;
	uint32_t ipc_set;
	uint8_t irq;
	uint8_t priority;
	uint8_t prescaler;
};

struct mchp_pic32mx_timer25_data {
	struct counter_alarm_cfg alarm_cfg;
	struct counter_top_cfg top_cfg;
	uint32_t freq;
};

static void mchp_pic32mx_timer25_isr(const void *arg)
{
	const struct device *dev = arg;
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;
	struct mchp_pic32mx_timer25_data *data = dev->data;

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);

	if (data->alarm_cfg.callback != NULL) {
		counter_alarm_callback_t cb = data->alarm_cfg.callback;
		uint32_t ticks = PIC32MX_REG(cfg->tmr);

		data->alarm_cfg.callback = NULL;
		cb(dev, 0U, ticks, data->alarm_cfg.user_data);
	} else if (data->top_cfg.callback != NULL) {
		counter_top_callback_t cb = data->top_cfg.callback;

		cb(dev, data->top_cfg.user_data);
	}
}

static int mchp_pic32mx_timer25_start(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER25_CON_SET) = TXCON_ON;
	return 0;
}

static int mchp_pic32mx_timer25_stop(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER25_CON_CLR) = TXCON_ON;
	return 0;
}

static int mchp_pic32mx_timer25_get_value(const struct device *dev, uint32_t *ticks)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	*ticks = PIC32MX_REG(cfg->tmr);
	return 0;
}

static int mchp_pic32mx_timer25_set_value(const struct device *dev, uint32_t ticks)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	if (ticks > PIC32MX_TIMER25_MAX_TOP) {
		return -EINVAL;
	}
	PIC32MX_REG(cfg->tmr) = ticks;
	return 0;
}

static int mchp_pic32mx_timer25_reset(const struct device *dev)
{
	return mchp_pic32mx_timer25_set_value(dev, 0U);
}

static int mchp_pic32mx_timer25_set_alarm(const struct device *dev, uint8_t chan_id,
					 const struct counter_alarm_cfg *alarm_cfg)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;
	struct mchp_pic32mx_timer25_data *data = dev->data;

	if (chan_id != 0U || alarm_cfg->ticks > PIC32MX_TIMER25_MAX_TOP) {
		return -EINVAL;
	}
	if (data->alarm_cfg.callback != NULL) {
		return -EBUSY;
	}

	/* PRx is both the top value and the compare register on Type B timers. */
	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->pr) = alarm_cfg->ticks;
	data->alarm_cfg = *alarm_cfg;
	PIC32MX_REG(cfg->iec_set) = BIT(cfg->irq);
	return 0;
}

static int mchp_pic32mx_timer25_cancel_alarm(const struct device *dev, uint8_t chan_id)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;
	struct mchp_pic32mx_timer25_data *data = dev->data;

	if (chan_id != 0U) {
		return -EINVAL;
	}
	PIC32MX_REG(cfg->iec_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	data->alarm_cfg.callback = NULL;
	return 0;
}

static int mchp_pic32mx_timer25_set_top_value(const struct device *dev,
					     const struct counter_top_cfg *top_cfg)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;
	struct mchp_pic32mx_timer25_data *data = dev->data;

	if (top_cfg->ticks > PIC32MX_TIMER25_MAX_TOP) {
		return -EINVAL;
	}
	if (data->alarm_cfg.callback != NULL) {
		return -EBUSY;
	}

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->pr) = top_cfg->ticks;
	data->top_cfg = *top_cfg;
	if (top_cfg->callback != NULL) {
		PIC32MX_REG(cfg->iec_set) = BIT(cfg->irq);
	} else {
		PIC32MX_REG(cfg->iec_clr) = BIT(cfg->irq);
	}
	return 0;
}

static uint32_t mchp_pic32mx_timer25_get_pending_int(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	return PIC32MX_REG(PIC32MX_IFS0) & BIT(cfg->irq);
}

static uint32_t mchp_pic32mx_timer25_get_top_value(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;

	return PIC32MX_REG(cfg->pr);
}

static uint32_t mchp_pic32mx_timer25_get_freq(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_data *data = dev->data;

	return data->freq;
}

static const struct counter_driver_api mchp_pic32mx_timer25_api = {
	.start = mchp_pic32mx_timer25_start,
	.stop = mchp_pic32mx_timer25_stop,
	.get_value = mchp_pic32mx_timer25_get_value,
	.reset = mchp_pic32mx_timer25_reset,
	.set_value = mchp_pic32mx_timer25_set_value,
	.set_alarm = mchp_pic32mx_timer25_set_alarm,
	.cancel_alarm = mchp_pic32mx_timer25_cancel_alarm,
	.set_top_value = mchp_pic32mx_timer25_set_top_value,
	.get_pending_int = mchp_pic32mx_timer25_get_pending_int,
	.get_top_value = mchp_pic32mx_timer25_get_top_value,
	.get_freq = mchp_pic32mx_timer25_get_freq,
};

static int mchp_pic32mx_timer25_init_common(const struct device *dev)
{
	const struct mchp_pic32mx_timer25_config *cfg = dev->config;
	struct mchp_pic32mx_timer25_data *data = dev->data;
	uint32_t pbdiv = (PIC32MX_REG(PIC32MX_OSCCON) & OSCCON_PBDIV_MASK) >>
			 OSCCON_PBDIV_SHIFT;
	uint32_t pbclk_freq = (2U * CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC) / (1U << pbdiv);

	/* DS60001156K Table 7-1: TMR2..TMR5 are vectors 8, 12, 16, 20 with
	 * flags in IFS0/IEC0 and priority in IPC2..IPC5<4:2>.
	 */
	if ((cfg->irq != 8U) && (cfg->irq != 12U) &&
	    (cfg->irq != 16U) && (cfg->irq != 20U)) {
		return -EINVAL;
	}
	if ((cfg->priority > 7U) || (cfg->prescaler > 7U)) {
		return -EINVAL;
	}

	PIC32MX_REG(cfg->con + PIC32MX_TIMER25_CON_CLR) = TXCON_ON;
	PIC32MX_REG(cfg->iec_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->ipc_clr) = PIC32MX_IPC_PRIO_MASK;
	PIC32MX_REG(cfg->ipc_set) = (cfg->priority << PIC32MX_IPC_PRIO_SHIFT) &
				    PIC32MX_IPC_PRIO_MASK;
	PIC32MX_REG(cfg->tmr) = 0;
	PIC32MX_REG(cfg->pr) = PIC32MX_TIMER25_MAX_TOP;
	PIC32MX_REG(cfg->con) = cfg->prescaler << TXCON_TCKPS_SHIFT;

	/* DS60001156K Figure 14-1 and Register 14-1: TCKPS 0..6 divide
	 * by 1..64 (powers of two), while 7 divides by 256 (no 1:128).
	 */
	static const uint32_t prescalers[] = {
		1U, 2U, 4U, 8U, 16U, 32U, 64U, 256U
	};

	data->freq = pbclk_freq / prescalers[cfg->prescaler];
	return 0;
}

#define MCHP_PIC32MX_TIMER25_INIT(inst)						\
	static int mchp_pic32mx_timer25_init_##inst(const struct device *dev)	\
	{									\
		IRQ_CONNECT(DT_INST_IRQN(inst), 0,				\
			    mchp_pic32mx_timer25_isr, DEVICE_DT_INST_GET(inst), 0); \
		return mchp_pic32mx_timer25_init_common(dev);			\
	}									\
										\
	static const struct mchp_pic32mx_timer25_config config_##inst = {	\
		.con = DT_INST_REG_ADDR(inst),					\
		.tmr = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER25_TMR_OFFSET,	\
		.pr = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER25_PR_OFFSET,	\
		.ifs_clr = PIC32MX_IFS0CLR,					\
		.iec_set = PIC32MX_IEC0SET,					\
		.iec_clr = PIC32MX_IEC0CLR,					\
		.ipc_clr = PIC32MX_IPC_FOR_IRQ(DT_INST_IRQN(inst)) + 0x4U,	\
		.ipc_set = PIC32MX_IPC_FOR_IRQ(DT_INST_IRQN(inst)) + 0x8U,	\
		.irq = DT_INST_IRQN(inst),					\
		.priority = DT_INST_IRQ_BY_IDX(inst, 0, priority),		\
		.prescaler = DT_INST_PROP(inst, prescaler),			\
	};									\
										\
	static struct mchp_pic32mx_timer25_data data_##inst;			\
										\
	DEVICE_DT_INST_DEFINE(inst, mchp_pic32mx_timer25_init_##inst, NULL,	\
			      &data_##inst, &config_##inst,			\
			      POST_KERNEL, CONFIG_COUNTER_INIT_PRIORITY,		\
			      &mchp_pic32mx_timer25_api);

DT_INST_FOREACH_STATUS_OKAY(MCHP_PIC32MX_TIMER25_INIT)
