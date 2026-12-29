/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Open-source reset stub for PIC32MX795F512L (DM320004), linked at physical
 * 0x1FC00000 (KSEG1 0xBFC00000 on reset). Reproduces the register-level early
 * initialization of the DM320004 boot flash: oscillator stabilization after
 * POR, shadow-set gp, CP0 exception/EIC state, and the shared bootstrap
 * exception vector at 0xBFC00180. Hands control to the application's
 * compatibility entry at 0x9D0012C4 (pic32_app_entry -> __start).
 *
 * Register facts: DS60001156K (CHECON, INTCON, BMX), DS61113C (CP0),
 * DS61108E (EIC), DS61112F (oscillator), M4K Software Manual 4.3.1.3.
 */

#define CP0_STATUS    $12
#define CP0_CAUSE     $13
#define CP0_EBASE     $15, 1
#define CP0_INTCTL    $12, 1
#define CP0_COUNT     $9
#define CP0_COMPARE   $11
#define CP0_SRSCTL    $15, 2
#define CP0_CONFIG    $16

#define INTCONSET     0xBF881008
#define INTCON_MVEC   0x00001000
#define APP_ENTRY     0x9D0012C4

	.section .boot_reset, "ax", @progbits
	.global _boot_reset
	.type _boot_reset, @function
	.set noreorder

_boot_reset:
	di
	ehb

	/* Allow the HS crystal and PLL to settle after a power-on reset before
	 * fetching instructions from program flash at the configured SYSCLK. */
	li	$t0, 200000
1:
	addiu	$t0, $t0, -1
	bnez	$t0, 1b
	nop

	/* KSEG1 (uncached) stack and global pointer. */
	li	$sp, 0xA0020000
	li	$gp, 0

	/* Initialize gp in the shadow register set selected by HSS. */
	mfc0	$t1, CP0_SRSCTL
	move	$t3, $t1
	ext	$t2, $t1, 26, 4
	ins	$t1, $t2, 6, 4
	mtc0	$t1, CP0_SRSCTL
	wrpgpr	$gp, $gp
	mtc0	$t3, CP0_SRSCTL

	/* Disable Core Timer and arm EIC vectors in program flash. */
	mtc0	$0, CP0_COUNT
	li	$t0, -1
	mtc0	$t0, CP0_COMPARE
	li	$t0, 0x9D000000
	mtc0	$t0, CP0_EBASE
	li	$t0, 0x00000020		/* IntCtl.VS = 1 (32 B/vector) */
	mtc0	$t0, CP0_INTCTL
	li	$t0, 0x00800000		/* Cause.IV = 1 (EIC) */
	mtc0	$t0, CP0_CAUSE

	/* Status: preserve SR/NMI/BEV, propagate Config.UDI to CEE, then
	 * clear BEV so exceptions use EBASE, and keep IE/EXL clear. */
	mfc0	$t0, CP0_CONFIG
	ext	$t1, $t0, 22, 1
	sll	$t1, $t1, 17
	mfc0	$t0, CP0_STATUS
	and	$t0, $t0, 0x00580000
	or	$t0, $t1, $t0
	mtc0	$t0, CP0_STATUS
	ehb
	mfc0	$t0, CP0_STATUS
	li	$t1, ~0x00400000
	and	$t0, $t0, $t1
	mtc0	$t0, CP0_STATUS
	ehb

	/* Multi-vector EIC mode. */
	li	$t0, INTCONSET
	li	$t1, INTCON_MVEC
	sw	$t1, 0($t0)

	li	$t0, APP_ENTRY
	jr	$t0
	nop
	.set reorder
	.size _boot_reset, . - _boot_reset

/* Bootstrap exception vector (EBASE + 0x180) while Status.BEV = 1: clear
 * BEV and hand control to the application entry, as the original boot does.
 */
	.section .boot_excpt, "ax", @progbits
	.global _boot_excpt
	.type _boot_excpt, @function
	.set noreorder
_boot_excpt:
	mfc0	$t0, CP0_CONFIG
	ext	$t1, $t0, 22, 1
	sll	$t1, $t1, 17
	mfc0	$t0, CP0_STATUS
	and	$t0, $t0, 0x00580000
	or	$t0, $t1, $t0
	mtc0	$t0, CP0_STATUS
	mfc0	$t0, CP0_STATUS
	li	$t1, ~0x00400000
	and	$t0, $t0, $t1
	mtc0	$t0, CP0_STATUS
	ehb
	li	$t0, APP_ENTRY
	jr	$t0
	nop
	.set reorder
	.size _boot_excpt, . - _boot_excpt
