/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ksmp.h>
#include <kernel_arch_interface.h>
#include <zephyr/arch/exception.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/kernel_structs.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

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

	/* Program flash wait states for 80 MHz SYSCLK (DS60001156K table 32-12:
	 * 2 wait states for 61-80 MHz). PREFEN<5:0> = 00 disables predictive
	 * prefetch, avoiding the DBE on interrupts during flash constant data
	 * reads described in DS80000480R erratum 43; matches getting-started's
	 * SYSTEMConfig(SYS_CFG_WAIT_STATES). */
	*(volatile uint32_t *)0xBF884000 = 0x00000002;

	/* INTCONSET = MVEC (multi-vector EIC mode) */
	*(volatile uint32_t *)0xBF881008 = 0x1000;

	/* Initialize gp in the shadow register set, as crt0.S does. */
	__asm__ volatile("wrpgpr $gp, $gp" ::: "memory");

	_kernel.cpus[0].irq_stack = z_interrupt_stacks + CONFIG_ISR_STACK_SIZE;
}

#ifdef CONFIG_PIC32MX_USB_CDC_CONSOLE
extern void pic32mx_usb_cdc_flush_polled(void);

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
	ARG_UNUSED(esf);

	/* Interrupts are locked on the fatal path: keep the weak handler's
	 * log flush and halt policy, then drain the CDC ring after all dump
	 * lines have been emitted.
	 */
	LOG_PANIC_PREPARE();
	z_fatal_pause_cpus();
	LOG_PANIC();
#ifdef CONFIG_RESET_ON_FATAL_ERROR
	EXCEPTION_DUMP("Resetting system");
	pic32mx_usb_cdc_flush_polled();
	sys_reboot(SYS_REBOOT_WARM);
#else
	EXCEPTION_DUMP("Halting system");
	pic32mx_usb_cdc_flush_polled();
	arch_system_halt(reason);
#endif
}
#endif /* CONFIG_PIC32MX_USB_CDC_CONSOLE */
