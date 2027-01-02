/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX 16-bit Output Compare PWM driver (DS60001156K §17, DS61111E §16).
 * Timer2 or Timer3 provides the period (PRy) and each OCx channel uses its
 * own OCxR/OCxRS duty registers in PWM mode (OCM = 110).
 */

#define DT_DRV_COMPAT microchip_pic32mx_oc_pwm

#include <errno.h>
#include <stdint.h>

#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

#define PIC32MX_OC_MAX_CHANNELS 5U
#define PIC32MX_OC_CON_OFFSET   0x00U
#define PIC32MX_OC_R_OFFSET     0x10U
#define PIC32MX_OC_RS_OFFSET    0x20U
#define PIC32MX_TIMER_CON_OFFSET    0x00U
#define PIC32MX_TIMER_CON_CLR_OFFSET 0x04U
#define PIC32MX_TIMER_CON_SET_OFFSET 0x08U
#define PIC32MX_TIMER_TMR_OFFSET 0x10U
#define PIC32MX_TIMER_PR_OFFSET  0x20U

#define OC_CON_ON               BIT(15)
#define OC_CON_OCTSEL           BIT(3)
#define OC_CON_OCM_PWM          0x6U
#define TXCON_ON                BIT(15)
#define TXCON_TCKPS_SHIFT       4
#define TXCON_T32               BIT(3)

/* TCKPS<6:4> shifts (DS60001156K Register 14-1): 1:1, 1:8, 1:64, 1:256. */
static const uint8_t pic32mx_pwm_tckps_shifts[4] = {0U, 3U, 6U, 8U};

#define PIC32MX_PWM_EXCLUSIVITY_ASSERTS() \
	BUILD_ASSERT( \
		!(DT_NODE_HAS_STATUS(DT_NODELABEL(pwm_t2), okay) && \
		  (DT_NODE_HAS_STATUS(DT_NODELABEL(timer2), okay) || \
		   DT_NODE_HAS_STATUS(DT_NODELABEL(timer23), okay) || \
		   DT_NODE_HAS_STATUS(DT_NODELABEL(pwm_t3), okay))) &&	\
		!(DT_NODE_HAS_STATUS(DT_NODELABEL(pwm_t3), okay) && \
		  (DT_NODE_HAS_STATUS(DT_NODELABEL(timer3), okay) || \
		   DT_NODE_HAS_STATUS(DT_NODELABEL(timer23), okay))), \
		"PWM controller conflicts with timer counter/pair")

PIC32MX_PWM_EXCLUSIVITY_ASSERTS();

struct pwm_pic32mx_oc_config {
	uint32_t timer_con;
	uint32_t timer_tmr;
	uint32_t timer_pr;
	uint32_t oc_con[PIC32MX_OC_MAX_CHANNELS];
	uint32_t oc_r[PIC32MX_OC_MAX_CHANNELS];
	uint32_t oc_rs[PIC32MX_OC_MAX_CHANNELS];
	uint8_t num_channels;
	uint8_t octsel;
};

struct pwm_pic32mx_oc_data {
	uint32_t pbclk;
	uint32_t period_ticks;
};

#define PWM_OC_ADDR(node_id, prop, idx) \
	DT_REG_ADDR(DT_PHANDLE_BY_IDX(node_id, prop, idx))
#define PWM_OC_CON(node_id, prop, idx) \
	(PWM_OC_ADDR(node_id, prop, idx) + PIC32MX_OC_CON_OFFSET)
#define PWM_OC_R(node_id, prop, idx) \
	(PWM_OC_ADDR(node_id, prop, idx) + PIC32MX_OC_R_OFFSET)
#define PWM_OC_RS(node_id, prop, idx) \
	(PWM_OC_ADDR(node_id, prop, idx) + PIC32MX_OC_RS_OFFSET)

#define PWM_PIC32MX_OC_INIT(inst) \
	BUILD_ASSERT( \
		DT_SAME_NODE(DT_INST_PHANDLE_BY_IDX(inst, \
			microchip_timer, 0), DT_NODELABEL(timer2)) || \
		DT_SAME_NODE(DT_INST_PHANDLE_BY_IDX(inst, \
			microchip_timer, 0), DT_NODELABEL(timer3)), \
		"PWM time base must be Timer2 or Timer3"); \
	static const struct pwm_pic32mx_oc_config config_##inst = { \
		.timer_con = DT_REG_ADDR( \
			DT_INST_PHANDLE_BY_IDX(inst, microchip_timer, 0)) + \
			PIC32MX_TIMER_CON_OFFSET, \
		.timer_tmr = DT_REG_ADDR( \
			DT_INST_PHANDLE_BY_IDX(inst, microchip_timer, 0)) + \
			PIC32MX_TIMER_TMR_OFFSET, \
		.timer_pr = DT_REG_ADDR( \
			DT_INST_PHANDLE_BY_IDX(inst, microchip_timer, 0)) + \
			PIC32MX_TIMER_PR_OFFSET, \
		.oc_con = { DT_INST_FOREACH_PROP_ELEM_SEP(inst,		\
				microchip_oc_modules, PWM_OC_CON, (,)) }, \
		.oc_r = { DT_INST_FOREACH_PROP_ELEM_SEP(inst, \
				microchip_oc_modules, PWM_OC_R, (,)) },	\
		.oc_rs = { DT_INST_FOREACH_PROP_ELEM_SEP(inst, \
				microchip_oc_modules, PWM_OC_RS, (,)) }, \
		.num_channels = DT_INST_PROP_LEN(inst, microchip_oc_modules), \
		.octsel = DT_SAME_NODE( \
			DT_INST_PHANDLE_BY_IDX(inst, microchip_timer, 0), \
			DT_NODELABEL(timer3)) ? 1U : 0U, \
	}; \
	static struct pwm_pic32mx_oc_data data_##inst; \
	DEVICE_DT_INST_DEFINE(inst, pwm_pic32mx_oc_init, NULL,		\
			      &data_##inst, &config_##inst, POST_KERNEL, \
			      CONFIG_PWM_INIT_PRIORITY, &pwm_pic32mx_oc_api);

static int pwm_pic32mx_oc_init(const struct device *dev)
{
	struct pwm_pic32mx_oc_data *data = dev->data;

	(void)clock_control_get_rate(
		DEVICE_DT_GET(DT_NODELABEL(pic32mx_clock)),
		(clock_control_subsys_t)PIC32MX_CLK_PBCLK, &data->pbclk);

	return 0;
}

static int pwm_pic32mx_oc_get_cycles_per_sec(const struct device *dev,
					     uint32_t channel, uint64_t *cycles)
{
	const struct pwm_pic32mx_oc_data *data = dev->data;

	ARG_UNUSED(channel);
	*cycles = data->pbclk;
	return 0;
}

static int pwm_pic32mx_oc_set_cycles(const struct device *dev, uint32_t channel,
				     uint32_t period_cycles,
				     uint32_t pulse_cycles, pwm_flags_t flags)
{
	const struct pwm_pic32mx_oc_config *cfg = dev->config;
	struct pwm_pic32mx_oc_data *data = dev->data;
	uint32_t tckps;
	uint32_t divisor;
	uint32_t period_ticks;
	uint32_t pulse_ticks;
	uint32_t con;

	if (channel >= cfg->num_channels) {
		return -EINVAL;
	}
	if ((flags & PWM_POLARITY_INVERTED) != 0U) {
		return -ENOTSUP;
	}
	if ((period_cycles < 2U) || (pulse_cycles > period_cycles)) {
		return -EINVAL;
	}

	/* Choose the smallest prescaler that fits PRy (16-bit). */
	for (tckps = 0U; tckps < ARRAY_SIZE(pic32mx_pwm_tckps_shifts);
	     tckps++) {
		divisor = 1U << pic32mx_pwm_tckps_shifts[tckps];
		if ((period_cycles / divisor) <= 65536U) {
			break;
		}
	}
	if (tckps == ARRAY_SIZE(pic32mx_pwm_tckps_shifts)) {
		return -EINVAL;
	}
	divisor = 1U << pic32mx_pwm_tckps_shifts[tckps];
	period_ticks = (period_cycles / divisor) - 1U;
	pulse_ticks = pulse_cycles / divisor;

	if ((data->period_ticks != 0U) &&
	    (data->period_ticks != period_ticks)) {
		return -ENOTSUP;
	}
	data->period_ticks = period_ticks;

	con = cfg->octsel ? OC_CON_OCTSEL : 0U;
	con |= OC_CON_OCM_PWM;

	PIC32MX_REG(cfg->timer_con + PIC32MX_TIMER_CON_CLR_OFFSET) = TXCON_ON;
	PIC32MX_REG(cfg->timer_pr) = period_ticks;
	PIC32MX_REG(cfg->timer_tmr) = 0U;

	/* OCxR is read-only in PWM mode: write initial duty before ON. */
	PIC32MX_REG(cfg->oc_con[channel]) = 0U;
	PIC32MX_REG(cfg->oc_r[channel]) = pulse_ticks;
	PIC32MX_REG(cfg->oc_rs[channel]) = pulse_ticks;
	PIC32MX_REG(cfg->oc_con[channel]) = con | OC_CON_ON;

	PIC32MX_REG(cfg->timer_con) = (tckps << TXCON_TCKPS_SHIFT) & ~TXCON_T32;
	PIC32MX_REG(cfg->timer_con + PIC32MX_TIMER_CON_SET_OFFSET) = TXCON_ON;
	return 0;
}

static const struct pwm_driver_api pwm_pic32mx_oc_api = {
	.get_cycles_per_sec = pwm_pic32mx_oc_get_cycles_per_sec,
	.set_cycles = pwm_pic32mx_oc_set_cycles,
};

DT_INST_FOREACH_STATUS_OKAY(PWM_PIC32MX_OC_INIT)
