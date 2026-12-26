/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/toolchain.h>
#include <mips/regdef.h>

/* Imports */
GTEXT(__initialize)

/* Exports */
GTEXT(__start)

SECTION_FUNC(vectors, __start)
	/* Early bring-up indicator: RD0..RD2 outputs, LED1 (RD0) on.
	 * TRISD = 0xBF8860C0, LATD = 0xBF8860E0 (PIC32MX795F512L). */
	la t0, 0xbf8860c0
	li t1, 0xfff8
	sw t1, 0(t0)
	la t0, 0xbf8860e0
	li t1, 0x0001
	sw t1, 0(t0)

	/* Call into Zephyr initialization. */
	la v0, __initialize
	jal v0

/*
 * Microchip's original boot flash code configures EBASE/Cause and jumps to
 * 0x9D0012C4 in program flash. Place a trampoline there so the unmodified
 * boot flash can start Zephyr cleanly.
 */
.section .app_entry, "ax", @progbits
GTEXT(pic32_app_entry)
pic32_app_entry:
	la v0, __start
	jr v0
	nop
