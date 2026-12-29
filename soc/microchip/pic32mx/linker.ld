/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * XIP linker script for PIC32MX795F512L (MIPS32 M4K, little-endian):
 *   - Program flash: physical 0x1D000000, KSEG0 0x9D000000 (512 KB)
 *   - RAM:           physical 0x00000000, KSEG0 0x80000000 (128 KB)
 *   - Boot flash:    physical 0x1FC00000, KSEG1 0xBFC00000 (12 KB)
 *     The reset stub at 0xBFC00000 and DEVCFG at 0xBFC02FF0 are programmed
 *     separately as part of the board image.
 */

#include <zephyr/linker/sections.h>
#include <zephyr/linker/linker-defs.h>
#include <zephyr/linker/linker-tool.h>

#define ROMABLE_REGION              FLASH
#define RAMABLE_REGION              RAM

#define _VECTOR_SECTION_NAME        vector
#define _EXCEPTION_SECTION_NAME     exceptions
#define _RESET_SECTION_NAME         reset

#define FLASH_BASE                  0x9D000000
#define FLASH_SIZE                  (CONFIG_PIC32MX_FLASH_SIZE * 1024)
#define RAM_BASE                    0x80000000
#define RAM_SIZE                    (CONFIG_PIC32MX_SRAM_SIZE * 1024)

MEMORY
{
    FLASH (rx)  : ORIGIN = FLASH_BASE, LENGTH = FLASH_SIZE
    RAM (rwx)   : ORIGIN = RAM_BASE, LENGTH = RAM_SIZE
    /* Used by and documented in include/linker/intlist.ld */
    IDT_LIST (wx) : ORIGIN = 0xFFFFF7FF, LENGTH = 2K
}

REGION_ALIAS("REGION_TEXT", FLASH);
REGION_ALIAS("REGION_RODATA", FLASH);
REGION_ALIAS("REGION_DATA_VMA", RAM);
REGION_ALIAS("REGION_DATA_LMA", FLASH);
REGION_ALIAS("REGION_BSS", RAM);

ENTRY(CONFIG_KERNEL_ENTRY)

PROVIDE (__memory_base = RAM_BASE);
PROVIDE (__memory_size = RAM_SIZE);
PROVIDE (__stack = RAM_BASE + (RAM_SIZE - 1024));

SECTIONS
{

#include <zephyr/linker/rel-sections.ld>
#include <zephyr/linker/llext-sections.ld>

    SECTION_PROLOGUE(_VECTOR_SECTION_NAME,,)
    {
        . = ALIGN(4);
        KEEP(*(.vectors.*))
    } GROUP_LINK_IN(ROMABLE_REGION)

    SECTION_PROLOGUE(_RESET_SECTION_NAME,,)
    {
        . = ALIGN(4);
        KEEP(*(.reset.*))
    } GROUP_LINK_IN(ROMABLE_REGION)

    /* PIC32MX exception entry points (EBASE = 0x9D000000, Cause.IV=1, BEV=0) */
    .gen_excpt 0x9D000180 : { KEEP(*(.gen_excpt)) } > FLASH
    .eic_vectors 0x9D000200 : { KEEP(*(.eic_vectors)) } > FLASH

    SECTION_PROLOGUE(_EXCEPTION_SECTION_NAME,,)
    {
        . = ALIGN(4);
        KEEP(*(".exception.entry.*"))
        *(".exception.other.*")
    } GROUP_LINK_IN(ROMABLE_REGION)

    /* Microchip boot flash jumps to 0x9D0012C4 in program flash. */
    .app_entry 0x9D0012C4 : { KEEP(*(.app_entry)) } > FLASH

    SECTION_PROLOGUE(_TEXT_SECTION_NAME,,)
    {
        . = ALIGN(4);
        *(.text)
        *(".text.*")
    } GROUP_LINK_IN(REGION_TEXT)

    __rodata_region_start = .;
#include <zephyr/linker/common-rom.ld>
#include <snippets-rom-sections.ld>
#include <zephyr/linker/thread-local-storage.ld>

    SECTION_PROLOGUE(_RODATA_SECTION_NAME,,)
    {
        . = ALIGN(8);
        *(.rodata)
        *(.rodata.*)
        *(.gnu.linkonce.r.*)
        *(.rodata1)
#include <snippets-rodata.ld>
    } GROUP_LINK_IN(REGION_RODATA)

#include <zephyr/linker/cplusplus-rom.ld>
    __rodata_region_end = .;

    SECTION_PROLOGUE(.plt,,)
    {
        *(.plt)
    }

    SECTION_PROLOGUE(.iplt,,)
    {
        *(.iplt)
    }

    SECTION_DATA_PROLOGUE(_DATA_SECTION_NAME,,)
    {
        . = ALIGN(8);
        _image_ram_start = .;
        __data_ram_start = .;
    __data_region_start = .;

        *(.data)
        *(.data.*)
        *(.gnu.linkonce.d.*)
        *(.sdata)
        *(.sdata.*)
        . = ALIGN(8);
        SORT(CONSTRUCTORS)
#include <snippets-rwdata.ld>
    } GROUP_DATA_LINK_IN(REGION_DATA_VMA, REGION_DATA_LMA)

#include <zephyr/linker/common-ram.ld>
#include <snippets-ram-sections.ld>
#include <snippets-data-sections.ld>

    __data_ram_end = .;
    __data_region_end = .;
    __data_region_load_start = LOADADDR(_DATA_SECTION_NAME);

    SECTION_DATA_PROLOGUE(_BSS_SECTION_NAME,(NOLOAD),)
    {
        . = ALIGN(4);
        __bss_start = .;
#include <snippets-bss.ld>
        *(.dynbss)
        *(.sbss)
        *(.sbss.*)
        *(.gnu.linkonce.b.*)
        *(.bss)
        *(.bss.*)
        *(.scommon)
        COMMON_SYMBOLS
        __bss_end = ALIGN(4);
    } GROUP_LINK_IN(REGION_BSS)

    SECTION_PROLOGUE(_NOINIT_SECTION_NAME,(NOLOAD),)
    {
        *(.noinit)
        *(.noinit.*)
#include <snippets-noinit.ld>
    } GROUP_LINK_IN(REGION_BSS)

#include <zephyr/linker/cplusplus-ram.ld>
#include <snippets-sections.ld>
#include <zephyr/linker/ram-end.ld>

    GROUP_END(RAMABLE_REGION)

#include <zephyr/linker/debug-sections.ld>

    .mdebug.abi32 : { KEEP(*(.mdebug.abi32)) }

    SECTION_PROLOGUE(.gnu.attributes, 0,)
    {
        KEEP(*(.gnu.attributes))
    }

    /DISCARD/ : {
        *(.MIPS.abiflags)
        *(.pdr)
        *(.reginfo)
    }
}
