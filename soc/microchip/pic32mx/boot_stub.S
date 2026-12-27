/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Open-source reset stub for PIC32MX795F512L, linked at physical 0x1FC00000
 * (KSEG1 0xBFC00000 on reset). It hands control directly to Zephyr's __start
 * in program flash; CP0 EBASE/Cause/INTCON and interrupt stacks are set up
 * later by soc_prep_hook().
 */

.section .boot_reset, "ax", @progbits
.global _boot_reset
.type _boot_reset, @function
.set noreorder
_boot_reset:
	di
	ehb
	li	$sp, 0x8001FC00		/* Top of the 128 KiB RAM minus 1 KiB */
	li	$gp, 0			/* Built with -G0: no gp-relative accesses */

	/* Jump to the Zephyr ELF entry (__start). The lui/ori pair is patched
	 * by scripts/pic32mx_devcfg.py --entry-elf during the build. ori is
	 * used instead of addiu so the low half is not sign-extended. */
	lui	$t0, 0x9D00
	ori	$t0, $t0, 0x0010
	jr	$t0
	nop
.set reorder
.size _boot_reset, . - _boot_reset
