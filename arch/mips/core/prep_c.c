/*
 * Copyright (c) 2020 Antony Pavlov <antonynpavlov@gmail.com>
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief Full C support initialization
 */

#include <zephyr/irq.h>
#include <zephyr/platform/hooks.h>
#include <zephyr/arch/cache.h>
#include <zephyr/arch/common/xip.h>
#include <zephyr/arch/common/init.h>
#include <zephyr/linker/linker-defs.h>

static void interrupt_init(void)
{
	extern char __isr_vec[];
	extern uint32_t mips_cp0_status_int_mask;
	unsigned long ebase;

	irq_lock();

	mips_cp0_status_int_mask = 0;

#ifndef CONFIG_MIPS_PIC32MX_EIC
	/* On Malta EBASE is in RAM (0x80000000) and the exception vector is
	 * copied there. On PIC32MX EBASE is 0x9D000000 in program flash
	 * (.gen_excpt / .eic_vectors), and 0x80000180..0x800001FF holds
	 * .bss (_kernel, slice_timeouts): copying there would corrupt the
	 * kernel state. */
	ebase = 0x80000000;

	memcpy((void *)(ebase + 0x180), __isr_vec, 0x80);
#else
	ARG_UNUSED(ebase);
#endif

	/*
	 * Disable boot exception vector in BOOTROM,
	 * use exception vector in RAM.
	 */
	write_c0_status(read_c0_status() & ~(ST0_BEV));
}

/**
 *
 * @brief Prepare to and run C code
 *
 * This routine prepares for the execution of and runs C code.
 *
 * @return N/A
 */

FUNC_NORETURN void z_prep_c(void)
{
	arch_bss_zero();
	arch_data_copy();

	/* After RAM init and before interrupt_init(): on PIC32MX EIC the
	 * Core Timer can interrupt during PRE_KERNEL_2, before z_init_cpu().
	 */
	soc_prep_hook();

	interrupt_init();
#if CONFIG_ARCH_CACHE
	arch_cache_init();
#endif

	z_cstart();
	CODE_UNREACHABLE;
}
