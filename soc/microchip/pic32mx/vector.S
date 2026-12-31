/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/toolchain.h>
#include <mips/regdef.h>

/* Imports */
GTEXT(__initialize)
GTEXT(__isr_vec)

/* Exports */
GTEXT(__start)
GTEXT(pic32mx_gen_excpt)
GTEXT(pic32mx_eic_vectors)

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
/* PIC32MX general exception entry: EBASE (0x9D000000) + 0x180.
 * Needed for syscalls (arch_swap / context switch) and faults while
 * Cause.IV=1 and BEV=0. */
.section .gen_excpt, "ax", @progbits
pic32mx_gen_excpt:
	la k0, __isr_vec
	jr k0
	nop

/* PIC32MX EIC multi-vector table: EBASE (0x9D000000) + 0x200 + vec * 32.
 * Matches Microchip's _vector_spacing = 1 (32 bytes per vector) and the
 * getting-started project linker script. Each vector loads its own vector
 * number into a0 before jumping to __isr_vec, so isr.S receives the Zephyr
 * IRQ number without reading INTSTAT.VEC (only defined in single-vector mode,
 * DS60001156K Register 7-2 Note 1). */
.section .eic_vectors, "ax", @progbits
pic32mx_eic_vectors:
	.set noreorder
	.macro PIC32MX_EIC_VECTOR num
	addiu a0, zero, \num
	j __isr_vec
	nop
	.fill 5, 4, 0
	.endm
	.set vec, 0
	.rept 64
	PIC32MX_EIC_VECTOR vec
	.set vec, vec + 1
	.endr
	.set reorder

.section .app_entry, "ax", @progbits
GTEXT(pic32_app_entry)
pic32_app_entry:
	la v0, __start
	jr v0
	nop
