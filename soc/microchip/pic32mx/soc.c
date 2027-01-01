/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/kernel_structs.h>

#include <pic32mx_regs.h>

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
	status |= ST0_BEV;
	__asm__ volatile("mtc0 %0, $12" :: "r"(status));

	__asm__ volatile(
		"li $t0, %0\n\t"           /* EBASE = program flash base */
		"mtc0 $t0, $15, 1\n\t"
		"li $t0, %1\n\t"           /* IntCtl.VS = 1 (32 bytes/vector) */
		"mtc0 $t0, $12, 1\n\t"
		"li $t0, %2\n\t"           /* Cause.IV = 1 (EIC) */
		"mtc0 $t0, $13\n\t"
		"mfc0 $t0, $12\n\t"
		"li $t1, %3\n\t"           /* clear BEV, EXL, IE */
		"and $t0, $t0, $t1\n\t"
		"mtc0 $t0, $12\n\t"
		"ehb"
		:: "i"(PIC32MX_EBASE), "i"(INTCTL_VS_32B),
		   "i"(PIC32MX_CAUSE_IV),
		   "i"(~(ST0_BEV | ST0_EXL | ST0_IE))
		: "$t0", "$t1", "memory");

	/* Program flash wait states for 80 MHz SYSCLK (DS60001156K table 32-12:
	 * 2 wait states for 61-80 MHz). PREFEN<5:0> = 00 disables predictive
	 * prefetch, avoiding the DBE on interrupts during flash constant data
	 * reads described in DS80000480R erratum 43; matches getting-started's
	 * SYSTEMConfig(SYS_CFG_WAIT_STATES). */
	PIC32MX_REG(PIC32MX_CHECON) = 0x00000002;

	/* INTCONSET = MVEC (multi-vector EIC mode) */
	PIC32MX_REG(PIC32MX_INTCONSET) = INTCON_MVEC;

	/* Initialize gp in the shadow register set, as crt0.S does. */
	__asm__ volatile("wrpgpr $gp, $gp" ::: "memory");

	_kernel.cpus[0].irq_stack = z_interrupt_stacks + CONFIG_ISR_STACK_SIZE;
}
