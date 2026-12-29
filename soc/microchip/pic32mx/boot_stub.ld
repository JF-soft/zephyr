/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Linker script for the PIC32MX boot-flash reset stub. The image uses physical
 * addresses so the resulting Intel HEX can be programmed directly by
 * pic32prog; DEVCFG words are added by scripts/pic32mx_devcfg.py at 0x1FC02FF0.
 */

ENTRY(_boot_reset)

MEMORY
{
	BOOT (rx) : ORIGIN = 0x1FC00000, LENGTH = 0x2FF0
}

SECTIONS
{
	.boot_reset 0x1FC00000 : { KEEP(*(.boot_reset)) } > BOOT
	.boot_excpt 0x1FC00180 : { KEEP(*(.boot_excpt)) } > BOOT
}
