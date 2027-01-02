/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the PIC32MX Type B 16-bit and 32-bit timer counters.
 * Register facts: DS60001156K Sections 7 and 14.
 */

#ifndef ZEPHYR_DRIVERS_COUNTER_MCHP_PIC32MX_TIMER_H_
#define ZEPHYR_DRIVERS_COUNTER_MCHP_PIC32MX_TIMER_H_

#include <zephyr/drivers/clock_control.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

/* DS60001156K Figure 14-1 and Register 14-1: TCKPS 0..6 divide by 1..64
 * (powers of two), while 7 divides by 256 (no 1:128 setting).
 */
static const uint32_t pic32mx_timer_prescalers[8] = {
	1U, 2U, 4U, 8U, 16U, 32U, 64U, 256U
};

static inline uint32_t pic32mx_timer_pbclk_freq(void)
{
	uint32_t rate = 0;
	int ret = clock_control_get_rate(
		DEVICE_DT_GET(DT_NODELABEL(pic32mx_clock)),
		(clock_control_subsys_t)PIC32MX_CLK_PBCLK, &rate);

	__ASSERT_NO_MSG(ret == 0);
	ARG_UNUSED(ret);
	return rate;
}

/* T2+T3 (timer23) and T4+T5 (timer45) are mutually exclusive with their
 * member 16-bit timers (T32=1 in even TxCON turns the pair into one 32-bit
 * counter; DS60001156K Section 14).
 */
#define PIC32MX_TIMER32_MODE_ASSERTS()					\
	BUILD_ASSERT(							\
		!(DT_NODE_HAS_STATUS(DT_NODELABEL(timer23), okay) &&	\
		  (DT_NODE_HAS_STATUS(DT_NODELABEL(timer2), okay) ||	\
		   DT_NODE_HAS_STATUS(DT_NODELABEL(timer3), okay))) &&	\
		!(DT_NODE_HAS_STATUS(DT_NODELABEL(timer45), okay) &&	\
		  (DT_NODE_HAS_STATUS(DT_NODELABEL(timer4), okay) ||	\
		   DT_NODE_HAS_STATUS(DT_NODELABEL(timer5), okay))),	\
		"32-bit timer pair conflicts with 16-bit member timer")

#endif /* ZEPHYR_DRIVERS_COUNTER_MCHP_PIC32MX_TIMER_H_ */
