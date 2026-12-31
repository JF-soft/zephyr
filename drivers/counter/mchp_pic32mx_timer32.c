/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX 32-bit synchronous timer counter (Timer23 or Timer45). Pairing is
 * selected by T32 in the even TxCON; the even timer holds the low half, the
 * odd timer the high half, and TyIF of the odd timer signals PR match
 * (DS60001156K Figure 14-2).
 */

#define DT_DRV_COMPAT microchip_pic32mx_timer32

#include <errno.h>

#include <zephyr/drivers/counter.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "mchp_pic32mx_timer.h"

#define PIC32MX_TIMER32_ODD_OFFSET 0x200U
#define PIC32MX_TIMER32_TMR_OFFSET 0x10U
#define PIC32MX_TIMER32_PR_OFFSET  0x20U
#define PIC32MX_TIMER32_CON_CLR    0x4U
#define PIC32MX_TIMER32_CON_SET    0x8U
#define PIC32MX_TIMER32_MAX_TOP    0xFFFFFFFFU

PIC32MX_TIMER32_MODE_ASSERTS();

struct mchp_pic32mx_timer32_config {
	struct counter_config_info info;
	uint32_t con;
	uint32_t tmr_l;
	uint32_t tmr_h;
	uint32_t pr_l;
	uint32_t pr_h;
	uint32_t ifs_clr;
	uint8_t irq;
	uint8_t prescaler;
};

struct mchp_pic32mx_timer32_data {
	struct counter_top_cfg top_cfg;
	uint32_t freq;
};

static void mchp_pic32mx_timer32_isr(const void *arg)
{
	const struct device *dev = arg;
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;
	struct mchp_pic32mx_timer32_data *data = dev->data;

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);

	if (data->top_cfg.callback != NULL) {
		counter_top_callback_t cb = data->top_cfg.callback;

		cb(dev, data->top_cfg.user_data);
	}
}

static int mchp_pic32mx_timer32_start(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER32_CON_CLR) = TXCON_ON;
	return 0;
}

static int mchp_pic32mx_timer32_stop(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	PIC32MX_REG(cfg->con + PIC32MX_TIMER32_CON_SET) = TXCON_ON;
	return 0;
}

/* On the 16-bit peripheral bus, writing the high half first and the low half
 * last commits the 32-bit value; reading the low half first latches the high
 * half for a consistent read.
 */
static void mchp_pic32mx_timer32_write_pair(uint32_t high_reg, uint32_t low_reg,
					    uint32_t value)
{
	PIC32MX_REG(high_reg) = value >> 16;
	PIC32MX_REG(low_reg) = value & 0xFFFFU;
}

static uint32_t mchp_pic32mx_timer32_read_pair(uint32_t high_reg,
					       uint32_t low_reg)
{
	uint32_t low = PIC32MX_REG(low_reg);

	return (PIC32MX_REG(high_reg) << 16) | low;
}

static int mchp_pic32mx_timer32_get_value(const struct device *dev,
					    uint32_t *ticks)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	*ticks = mchp_pic32mx_timer32_read_pair(cfg->tmr_h, cfg->tmr_l);
	return 0;
}

static int mchp_pic32mx_timer32_set_value(const struct device *dev,
					    uint32_t ticks)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	if (ticks > PIC32MX_TIMER32_MAX_TOP) {
		return -EINVAL;
	}
	mchp_pic32mx_timer32_write_pair(cfg->tmr_h, cfg->tmr_l, ticks);
	return 0;
}

static int mchp_pic32mx_timer32_reset(const struct device *dev)
{
	return mchp_pic32mx_timer32_set_value(dev, 0U);
}

static int mchp_pic32mx_timer32_set_top_value(const struct device *dev,
				    const struct counter_top_cfg *top_cfg)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;
	struct mchp_pic32mx_timer32_data *data = dev->data;
	uint32_t cur;

	cur = mchp_pic32mx_timer32_read_pair(cfg->tmr_h, cfg->tmr_l);
	if ((top_cfg->flags & COUNTER_TOP_CFG_DONT_RESET) != 0U) {
		if (cur >= top_cfg->ticks) {
			if ((top_cfg->flags &
			     COUNTER_TOP_CFG_RESET_WHEN_LATE) == 0U) {
				return -ETIME;
			}
			(void)mchp_pic32mx_timer32_reset(dev);
		}
	} else {
		(void)mchp_pic32mx_timer32_reset(dev);
	}

	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	mchp_pic32mx_timer32_write_pair(cfg->pr_h, cfg->pr_l, top_cfg->ticks);

	data->top_cfg = *top_cfg;
	if (top_cfg->callback != NULL) {
		irq_enable(cfg->irq);
	} else {
		irq_disable(cfg->irq);
	}
	return 0;
}

static uint32_t mchp_pic32mx_timer32_get_pending_int(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	return PIC32MX_REG(PIC32MX_IFS0) & BIT(cfg->irq);
}

static uint32_t mchp_pic32mx_timer32_get_top_value(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;

	return mchp_pic32mx_timer32_read_pair(cfg->pr_h, cfg->pr_l);
}

static uint32_t mchp_pic32mx_timer32_get_freq(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_data *data = dev->data;

	return data->freq;
}

static DEVICE_API(counter, mchp_pic32mx_timer32_api) = {
	.start = mchp_pic32mx_timer32_start,
	.stop = mchp_pic32mx_timer32_stop,
	.get_value = mchp_pic32mx_timer32_get_value,
	.reset = mchp_pic32mx_timer32_reset,
	.set_value = mchp_pic32mx_timer32_set_value,
	.set_top_value = mchp_pic32mx_timer32_set_top_value,
	.get_pending_int = mchp_pic32mx_timer32_get_pending_int,
	.get_top_value = mchp_pic32mx_timer32_get_top_value,
	.get_freq = mchp_pic32mx_timer32_get_freq,
};

static int mchp_pic32mx_timer32_init_common(const struct device *dev)
{
	const struct mchp_pic32mx_timer32_config *cfg = dev->config;
	struct mchp_pic32mx_timer32_data *data = dev->data;

	/* In 32-bit mode the odd timer's TyIF signals PR match: T3IF (12)
	 * for Timer23, T5IF (20) for Timer45 (DS60001156K Figure 14-2).
	 */
	if ((cfg->irq != 12U) && (cfg->irq != 20U)) {
		return -EINVAL;
	}
	if (cfg->prescaler >= ARRAY_SIZE(pic32mx_timer_prescalers)) {
		return -EINVAL;
	}

	PIC32MX_REG(cfg->con + PIC32MX_TIMER32_CON_CLR) = TXCON_ON;
	irq_disable(cfg->irq);
	PIC32MX_REG(cfg->ifs_clr) = BIT(cfg->irq);
	mchp_pic32mx_timer32_write_pair(cfg->tmr_h, cfg->tmr_l, 0U);
	mchp_pic32mx_timer32_write_pair(cfg->pr_h, cfg->pr_l,
					PIC32MX_TIMER32_MAX_TOP);
	PIC32MX_REG(cfg->con + PIC32MX_TIMER32_ODD_OFFSET) = 0U;
	PIC32MX_REG(cfg->con) = TXCON_T32 |
				(cfg->prescaler << TXCON_TCKPS_SHIFT);

	data->freq = pic32mx_timer_pbclk_freq() /
		     pic32mx_timer_prescalers[cfg->prescaler];
	return 0;
}

#define MCHP_PIC32MX_TIMER32_INIT(inst) \
	static int mchp_pic32mx_timer32_init_##inst(const struct device *dev) \
	{ \
		IRQ_CONNECT(DT_INST_IRQN(inst),				\
			    DT_INST_IRQ_BY_IDX(inst, 0, priority),	\
			    mchp_pic32mx_timer32_isr, \
			    DEVICE_DT_INST_GET(inst), 0); \
		return mchp_pic32mx_timer32_init_common(dev); \
	} \
 \
	static const struct mchp_pic32mx_timer32_config config_##inst = { \
		.info = {						\
			.freq = 0U,					\
			.max_top_value = PIC32MX_TIMER32_MAX_TOP,	\
			.flags = COUNTER_CONFIG_INFO_COUNT_UP,		\
			.channels = 0U,					\
		},							\
		.con = DT_INST_REG_ADDR(inst), \
		.tmr_l = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER32_TMR_OFFSET, \
		.tmr_h = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER32_ODD_OFFSET + \
			 PIC32MX_TIMER32_TMR_OFFSET, \
		.pr_l = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER32_PR_OFFSET, \
		.pr_h = DT_INST_REG_ADDR(inst) + PIC32MX_TIMER32_ODD_OFFSET + \
			PIC32MX_TIMER32_PR_OFFSET, \
		.ifs_clr = PIC32MX_IFS0CLR, \
		.irq = DT_INST_IRQN(inst), \
		.prescaler = DT_INST_PROP(inst, prescaler), \
	}; \
 \
	static struct mchp_pic32mx_timer32_data data_##inst; \
 \
	DEVICE_DT_INST_DEFINE(inst, mchp_pic32mx_timer32_init_##inst, NULL, \
			      &data_##inst, &config_##inst, \
			      POST_KERNEL, CONFIG_COUNTER_INIT_PRIORITY, \
			      &mchp_pic32mx_timer32_api);

DT_INST_FOREACH_STATUS_OKAY(MCHP_PIC32MX_TIMER32_INIT)
