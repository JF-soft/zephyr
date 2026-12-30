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
#include <zephyr/drivers/timer/system_timer.h>
#include <zephyr/irq.h>

#define T1CON    (*(volatile uint32_t *)0xBF800600)
#define TMR1     (*(volatile uint32_t *)0xBF800610)
#define PR1      (*(volatile uint32_t *)0xBF800620)
#define IFS0CLR  (*(volatile uint32_t *)0xBF881034)
#define IEC0SET  (*(volatile uint32_t *)0xBF881068)
#define IPC1SET  (*(volatile uint32_t *)0xBF8810A8)
#define OSCCON   (*(volatile uint32_t *)0xBF80F000U)

#define PIC32MX_TIMER1_IRQ 4
#define T1IF               BIT(4)
#define OSCCON_PBDIV_SHIFT 19
#define OSCCON_PBDIV_MASK  (0x3U << OSCCON_PBDIV_SHIFT)
#define T1CON_ON           BIT(15)
#define T1CON_TCKPS_SHIFT  4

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

static ALWAYS_INLINE uint32_t cp0_count(void)
{
	uint32_t val;

	__asm__ volatile("mfc0 %0, $9" : "=r"(val));
	return val;
}

static void timer1_isr(const void *arg)
{
	ARG_UNUSED(arg);

	IFS0CLR = T1IF;

	uint32_t ticks = (cp0_count() - last_cycle) / CP0_CYC_PER_TICK;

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
	return cp0_count();
}

static int sys_clock_driver_init(void)
{
	uint32_t pbdiv = (OSCCON & OSCCON_PBDIV_MASK) >> OSCCON_PBDIV_SHIFT;
	uint32_t pbclk_freq = SYSCLK_FREQ / (1U << pbdiv);
	uint32_t pb_cyc_per_tick = pbclk_freq / CONFIG_SYS_CLOCK_TICKS_PER_SEC;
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

	IRQ_CONNECT(PIC32MX_TIMER1_IRQ, 0, timer1_isr, NULL, 0);

	T1CON = 0;
	TMR1 = 0;
	PR1 = (pb_cyc_per_tick >> tckps_shifts[tckps]) - 1U;
	IPC1SET = 0x8;        /* T1IP = 2 */
	IFS0CLR = T1IF;
	IEC0SET = T1IF;       /* T1IE */

	last_cycle = cp0_count();
	T1CON = T1CON_ON | (tckps << T1CON_TCKPS_SHIFT);
	irq_enable(PIC32MX_TIMER1_IRQ);

	return 0;
}

SYS_INIT(sys_clock_driver_init, PRE_KERNEL_2,
	 CONFIG_SYSTEM_CLOCK_INIT_PRIORITY);
