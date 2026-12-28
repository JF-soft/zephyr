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

#define PIC32MX_TIMER1_IRQ 4
#define T1IF               BIT(4)

/* PIC32MX-FIX-2: this comment is wrong about PBCLK. With
 * DEVCFG1.FPBDIV=2, PBCLK = SYSCLK/4 = 20 MHz; only the M4K CP0 Count
 * runs at SYSCLK/2 = 40 MHz, independently of PBDIV (DS61113C 2.2.3,
 * DS61112F 6.3.2). Do NOT derive CP0_CYC_PER_TICK from PBCLK: the tick
 * announce uses cp0_count() and would then run at half speed.
 * Read OSCCON (0xBF80F000, PBDIV<20:19>, divisor = 1 << PBDIV) at init
 * and compute PR1 = (SYSCLK/2 / divisor) / CONFIG_SYS_CLOCK_TICKS_PER_SEC
 * - 1, so any boot flash configuration works. See
 * docs/pic32mx-fixes-review.md in the workspace root.
 */
/* Both PBCLK and the M4K CP0 Count run at SYSCLK/2 (40 MHz at 80 MHz SYSCLK;
 * see getting-started/core.h: FCP0 = FCPU / 2), which is the frequency
 * declared by CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC. */
#define PBCLK_FREQ      CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC
#define CP0_CYC_PER_TICK (PBCLK_FREQ / CONFIG_SYS_CLOCK_TICKS_PER_SEC)
#define PB_CYC_PER_TICK (PBCLK_FREQ / CONFIG_SYS_CLOCK_TICKS_PER_SEC)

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
	IRQ_CONNECT(PIC32MX_TIMER1_IRQ, 0, timer1_isr, NULL, 0);

	/* Same sequence as getting-started/main.c:init_timer1(). */
	T1CON = 0;
	TMR1 = 0;
	/* PIC32MX-FIX-2: PB_CYC_PER_TICK assumes PBCLK = 40 MHz; Timer1 is
	 * clocked by PBCLK (T1CON=0: TCS=0, 1:1), so at 20 MHz this yields
	 * 50 Hz interrupts for 100 Hz ticks. sys_clock_announce() still uses
	 * CP0 Count (40 MHz), so there is no cumulative drift, only 2x worse
	 * tick granularity. Replace with a PR1 computed from OSCCON.PBDIV at
	 * init. Acceptance note: k_sleep(K_SECONDS(60)) +/-1 % passes even
	 * unfixed; measure the Timer1 interrupt rate or a short sleep, and
	 * report the OSCCON value read.
	 */
	PR1 = PB_CYC_PER_TICK - 1;
	IPC1SET = 0x8;        /* T1IP = 2 */
	IFS0CLR = T1IF;
	IEC0SET = T1IF;       /* T1IE */

	last_cycle = cp0_count();
	T1CON = 0x8000;       /* T1ON */
	irq_enable(PIC32MX_TIMER1_IRQ);

	return 0;
}

SYS_INIT(sys_clock_driver_init, PRE_KERNEL_2,
	 CONFIG_SYSTEM_CLOCK_INIT_PRIORITY);
