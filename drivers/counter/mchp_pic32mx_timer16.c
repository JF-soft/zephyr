/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX 16-bit Type B timer counter (Timer2..Timer5). Timer1 is reserved
 * for the periodic system clock. PRx is the period/top value and its match
 * raises TxIF. Register facts: DS60001156K Sections 7 and 14.
 */

#define DT_DRV_COMPAT microchip_pic32mx_timer16

#include <errno.h>

#include <zephyr/drivers/counter.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "mchp_pic32mx_timer.h"

#define PIC32MX_TIMER16_TMR_OFFSET 0x10U
#define PIC32MX_TIMER16_PR_OFFSET  0x20U
#define PIC32MX_TIMER16_CON_CLR    0x4U
#define PIC32MX_TIMER16_CON_SET    0x8U
#define PIC32MX_TIMER16_MAX_TOP    0xFFFFU

PIC32MX_TIMER32_MODE_ASSERTS();

struct mchp_pic32mx_timer16_config {
	struct counter_config_info info;
	uint32_t con;
	uint32_t tmr;
	uint32_t pr;
	uint32_t ifs_clr;
	uint8_t irq;
	uint8_t prescaler;
};

struct mchp_pic32mx_timer16_data {
	struct counter_top_cfg top_cfg;
	uint32_t freq;
};

static void mchp_pic32mx_timer16_isr(const void *arg)
{
	const struct device *dev = arg;
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;
	struct mchp_pic32mx_timer16_data *data = dev->data;

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);

	if (data->top_cfg.callback != NULL) {
		counter_top_callback_t cb = data->top_cfg.callback;

		cb(dev, data->top_cfg.user_data);
	}
}

static int mchp_pic32mx_timer16_start(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER16_CON_SET) = TXCON_ON;
	return 0;
}

static int mchp_pic32mx_timer16_stop(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER16_CON_CLR) = TXCON_ON;
	return 0;
}

static int mchp_pic32mx_timer16_get_value(const struct device *dev,
					    uint32_t *ticks)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	*ticks = PIC32MX_REG(cfg->tmr);
	return 0;
}

static int mchp_pic32mx_timer16_set_value(const struct device *dev,
					    uint32_t ticks)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	if (ticks > PIC32MX_TIMER16_MAX_TOP) {
		return -EINVAL;
	}
	PIC32MX_REG(cfg->tmr) = ticks;
	return 0;
}

static int mchp_pic32mx_timer16_reset(const struct device *dev)
{
	return mchp_pic32mx_timer16_set_value(dev, 0U);
}

static int mchp_pic32mx_timer16_set_top_value(const struct device *dev,
				    const struct counter_top_cfg *top_cfg)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;
	struct mchp_pic32mx_timer16_data *data = dev->data;
	uint32_t cur;
	int ret = 0;

	if (top_cfg->ticks > PIC32MX_TIMER16_MAX_TOP) {
		return -EINVAL;
	}

	cur = PIC32MX_REG(cfg->tmr);
	if ((top_cfg->flags & COUNTER_TOP_CFG_DONT_RESET) != 0U) {
		if (cur >= top_cfg->ticks) {
			ret = -ETIME;
			if ((top_cfg->flags &
			     COUNTER_TOP_CFG_RESET_WHEN_LATE) != 0U) {
				(void)mchp_pic32mx_timer16_reset(dev);
			}
		}
	} else {
		(void)mchp_pic32mx_timer16_reset(dev);
	}

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->pr) = top_cfg->ticks;

	/* No alarm channels exist: the top callback owns this timer's IRQ. */
	data->top_cfg = *top_cfg;
	if (top_cfg->callback != NULL) {
		irq_enable(cfg->irq);
	} else {
		irq_disable(cfg->irq);
	}
	return ret;
}

static uint32_t mchp_pic32mx_timer16_get_pending_int(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	return PIC32MX_REG(PIC32MX_IFS0) & BIT(cfg->irq);
}

static uint32_t mchp_pic32mx_timer16_get_top_value(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;

	return PIC32MX_REG(cfg->pr);
}

static uint32_t mchp_pic32mx_timer16_get_freq(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_data *data = dev->data;

	return data->freq;
}

static DEVICE_API(counter, mchp_pic32mx_timer16_api) = {
	.start = mchp_pic32mx_timer16_start,
	.stop = mchp_pic32mx_timer16_stop,
	.get_value = mchp_pic32mx_timer16_get_value,
	.reset = mchp_pic32mx_timer16_reset,
	.set_value = mchp_pic32mx_timer16_set_value,
	.set_top_value = mchp_pic32mx_timer16_set_top_value,
	.get_pending_int = mchp_pic32mx_timer16_get_pending_int,
	.get_top_value = mchp_pic32mx_timer16_get_top_value,
	.get_freq = mchp_pic32mx_timer16_get_freq,
};

static int mchp_pic32mx_timer16_init_common(const struct device *dev)
{
	const struct mchp_pic32mx_timer16_config *cfg = dev->config;
	struct mchp_pic32mx_timer16_data *data = dev->data;

	/* DS60001156K Table 7-1: TMR2..TMR5 are vectors 8, 12, 16, 20 with
	 * flags in IFS0/IEC0 and priority in IPC2..IPC5<4:2>.
	 */
	if ((cfg->irq != 8U) && (cfg->irq != 12U) &&
	    (cfg->irq != 16U) && (cfg->irq != 20U)) {
		return -EINVAL;
	}
	if (cfg->prescaler >= ARRAY_SIZE(pic32mx_timer_prescalers)) {
		return -EINVAL;
	}

	PIC32MX_REG(cfg->con + PIC32MX_TIMER16_CON_CLR) = TXCON_ON;
	irq_disable(cfg->irq);
	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	PIC32MX_REG(cfg->tmr) = 0;
	PIC32MX_REG(cfg->pr) = PIC32MX_TIMER16_MAX_TOP;
	PIC32MX_REG(cfg->con) = cfg->prescaler << TXCON_TCKPS_SHIFT;

	data->freq = pic32mx_timer_pbclk_freq() /
		     pic32mx_timer_prescalers[cfg->prescaler];
	return 0;
}

#define MCHP_PIC32MX_TIMER16_INIT(inst) \
	static int mchp_pic32mx_timer16_init_##inst(const struct device *dev) \
	{ \
		IRQ_CONNECT(DT_INST_IRQN(inst),				\
			    DT_INST_IRQ_BY_IDX(inst, 0, priority),	\
			    mchp_pic32mx_timer16_isr, \
			    DEVICE_DT_INST_GET(inst), 0); \
		return mchp_pic32mx_timer16_init_common(dev); \
	} \
 \
	static const struct mchp_pic32mx_timer16_config config_##inst = { \
		.info = {						\
			.freq = 0U,					\
			.max_top_value = PIC32MX_TIMER16_MAX_TOP,	\
			.flags = COUNTER_CONFIG_INFO_COUNT_UP,		\
			.channels = 0U,					\
		},							\
		.con = DT_INST_REG_ADDR(inst), \
		.tmr = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER16_TMR_OFFSET, \
		.pr = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER16_PR_OFFSET, \
		.ifs_clr = PIC32MX_IFS0CLR, \
		.irq = DT_INST_IRQN(inst), \
		.prescaler = DT_INST_PROP(inst, prescaler), \
	}; \
 \
	static struct mchp_pic32mx_timer16_data data_##inst; \
 \
	DEVICE_DT_INST_DEFINE(inst, mchp_pic32mx_timer16_init_##inst, NULL, \
			      &data_##inst, &config_##inst, \
			      POST_KERNEL, CONFIG_COUNTER_INIT_PRIORITY, \
			      &mchp_pic32mx_timer16_api);

DT_INST_FOREACH_STATUS_OKAY(MCHP_PIC32MX_TIMER16_INIT)
