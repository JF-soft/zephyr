/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel_structs.h>

extern char z_interrupt_stacks[];

void soc_prep_hook(void)
{
	uint32_t status;

	/*
	 * Reproduce INT_configure_system(INT_SYSTEM_CONFIG_MULT_VECTOR) from
	 * the verified getting-started project. Zephyr's __initialize clears
	 * CP0_CAUSE (and thus Cause.IV), so EIC must be armed again after RAM
	 * init and before any driver enables interrupts.
	 */
	__asm__ volatile("di" ::: "memory");

	status = 0;
	__asm__ volatile("mfc0 %0, $12" : "=r"(status));
	status |= 0x00400000;           /* Status.BEV = 1 */
	__asm__ volatile("mtc0 %0, $12" :: "r"(status));

	__asm__ volatile(
		"li $t0, 0x9D000000\n\t"   /* EBASE = program flash base */
		"mtc0 $t0, $15, 1\n\t"
		"li $t0, 0x00000020\n\t"   /* IntCtl.VS = 1 (32 bytes/vector) */
		"mtc0 $t0, $12, 1\n\t"
		"li $t0, 0x00800000\n\t"   /* Cause.IV = 1 (EIC) */
		"mtc0 $t0, $13\n\t"
		"mfc0 $t0, $12\n\t"
		"li $t1, ~0x00400003\n\t"  /* clear BEV, EXL, IE */
		"and $t0, $t0, $t1\n\t"
		"mtc0 $t0, $12\n\t"
		"ehb"
		::: "$t0", "$t1", "memory");

	/* INTCONSET = MVEC (multi-vector EIC mode) */
	*(volatile uint32_t *)0xBF881008 = 0x1000;

	/* Initialize gp in the shadow register set, as crt0.S does. */
	__asm__ volatile("wrpgpr $gp, $gp" ::: "memory");

	_kernel.cpus[0].irq_stack = z_interrupt_stacks + CONFIG_ISR_STACK_SIZE;


}
