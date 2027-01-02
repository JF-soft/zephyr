/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX Timer1 periodic system clock. Uses the same Timer1 configuration
 * as the verified getting-started project (PR1 = PBCLK / tick_rate, vector 4,
 * IPC1 priority 2) and the free-running M4K CP0 Count as the 32-bit cycle
 * source.
 */

#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/timer/system_timer.h>
#include <zephyr/irq.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

#include "mips_cp0_timer.h"

#define TIMER1_NODE DT_CHOSEN(zephyr_system_timer)

/* Type A Timer1 register offsets from T1CON (DS60001156K §13). */
#define PIC32MX_T1_TMR_OFFSET 0x10U
#define PIC32MX_T1_PR_OFFSET  0x20U

/* Timer1 is the fixed RTOS systick, not a user-configurable device. */
BUILD_ASSERT(DT_SAME_NODE(TIMER1_NODE, DT_NODELABEL(timer1)),
	     "zephyr,system-timer must be Timer1");
BUILD_ASSERT(DT_NODE_HAS_STATUS(TIMER1_NODE, okay),
	     "Timer1 systick must stay enabled");
BUILD_ASSERT(DT_IRQN(TIMER1_NODE) == 4,
	     "Timer1 systick must use EIC vector 4");
BUILD_ASSERT(DT_IRQ_BY_IDX(TIMER1_NODE, 0, priority) == 1,
	     "Timer1 systick priority must be 1");

/* The M4K CP0 Count increments every other SYSCLK cycle, independent of
 * PBDIV (DS61113C 2.2.3). PBCLK is SYSCLK / (1 << PBDIV<20:19>)
 * (DS61112F 6.3.2), so with FPBDIV=2 it is SYSCLK/4, not SYSCLK/2.
 */
#define SYSCLK_FREQ      (2U * CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC)
#define CP0_CYC_PER_TICK (CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC / \
			  CONFIG_SYS_CLOCK_TICKS_PER_SEC)

/* Worst case is PBDIV=0 (PBCLK = SYSCLK_FREQ) with the 1:256 prescaler:
 * PR1 is 16-bit, so the tick period must fit in 65536 * 256 PBCLK cycles.
 * At 80 MHz SYSCLK this only rejects rates below ~5 ticks/s.
 */
BUILD_ASSERT(SYSCLK_FREQ / CONFIG_SYS_CLOCK_TICKS_PER_SEC <= 65536U * 256U,
	     "System tick too slow for PIC32MX Timer1 prescaler");

static uint32_t last_cycle;

static void timer1_isr(const void *arg)
{
	ARG_UNUSED(arg);

	PIC32MX_REG(PIC32MX_IFS0CLR) = T1IF;

	uint32_t ticks = (mips_cp0_count() - last_cycle) / CP0_CYC_PER_TICK;

	if (ticks > 0) {
		last_cycle += ticks * CP0_CYC_PER_TICK;
		sys_clock_announce(ticks);
	}
}

void sys_clock_set_timeout(sys_clock_ticks_t ticks, bool idle)
{
	ARG_UNUSED(ticks);
	ARG_UNUSED(idle);
}

sys_clock_ticks_t sys_clock_elapsed(void)
{
	return 0;
}

uint32_t sys_clock_cycle_get_32(void)
{
	return mips_cp0_count();
}

static int sys_clock_driver_init(void)
{
	uint32_t pbclk_freq = 0;
	uint32_t pb_cyc_per_tick;

	(void)clock_control_get_rate(
		DEVICE_DT_GET(DT_NODELABEL(pic32mx_clock)),
		(clock_control_subsys_t)PIC32MX_CLK_PBCLK, &pbclk_freq);
	pb_cyc_per_tick = pbclk_freq / CONFIG_SYS_CLOCK_TICKS_PER_SEC;
	/* Timer1 TCKPS<1:0> shifts (DS60001156K REGISTER 14-2):
	 * 00 = 1:1, 01 = 1:8, 10 = 1:64, 11 = 1:256.
	 */
	static const uint8_t tckps_shifts[4] = {0U, 3U, 6U, 8U};
	uint32_t tckps;

	/* PR1 is 16-bit; pick the smallest prescaler that fits the tick
	 * period derived from the boot's DEVCFG1.PBDIV.
	 */
	for (tckps = 0U; tckps < ARRAY_SIZE(tckps_shifts); tckps++) {
		if ((pb_cyc_per_tick >> tckps_shifts[tckps]) <= 65536U) {
			break;
		}
	}
	if (tckps == ARRAY_SIZE(tckps_shifts)) {
		__ASSERT(0, "No Timer1 prescaler fits PR1");
		CODE_UNREACHABLE;
	}

	IRQ_CONNECT(DT_IRQN(TIMER1_NODE),
		    DT_IRQ_BY_IDX(TIMER1_NODE, 0, priority),
		    timer1_isr, NULL, 0);

	uint32_t base = DT_REG_ADDR(TIMER1_NODE);

	PIC32MX_REG(base) = 0;
	PIC32MX_REG(base + PIC32MX_T1_TMR_OFFSET) = 0;
	PIC32MX_REG(base + PIC32MX_T1_PR_OFFSET) =
		(pb_cyc_per_tick >> tckps_shifts[tckps]) - 1U;
	PIC32MX_REG(PIC32MX_IFS0CLR) = T1IF;

	last_cycle = mips_cp0_count();
	PIC32MX_REG(base) = T1CON_ON | (tckps << T1CON_TCKPS_SHIFT);
	irq_enable(DT_IRQN(TIMER1_NODE));

	return 0;
}

SYS_INIT(sys_clock_driver_init, PRE_KERNEL_2,
	 CONFIG_SYSTEM_CLOCK_INIT_PRIORITY);
