# Copyright (c) 2026 Jonatan R. Fischer
# SPDX-License-Identifier: Apache-2.0

# PIC32MX795F512L: MIPS32 M4K Release 2, o32, little-endian, soft-float.
# Zephyr's target_mips.cmake already supplies -EL, -msoft-float, -G0,
# -mno-gpopt and -fno-pic; the M4K ISA is selected here so qemu_malta
# (MIPS32 R1) is unaffected.
zephyr_compile_options(
  -march=mips32r2
  -mabi=32
  ${TOOLCHAIN_C_FLAGS}
)

zephyr_ld_options(
  -march=mips32r2
  -mabi=32
  ${TOOLCHAIN_LD_FLAGS}
)

zephyr_sources(vector.S)
zephyr_sources_ifdef(CONFIG_SOC_PREP_HOOK soc.c)

if(CONFIG_PIC32MX_USB_CDC_CONSOLE)
  set(MSTACK_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/mstack)

  # M-Stack (Apache-2.0, vendored in mstack/) expects the XC32 compiler
  # environment; force-include our minimal xc.h shim as XC32 does.
  zephyr_compile_definitions(__PIC32MX__ __32MX795F512L__ __XC32__=1 __ZEPHYR__)

  zephyr_include_directories(
    .
    ${MSTACK_ROOT}
    ${MSTACK_ROOT}/usb/include
    ${MSTACK_ROOT}/usb/src
  )

  zephyr_sources(
    usb_cdc_console.c
    ${MSTACK_ROOT}/pic32mx_sfr.S
    ${MSTACK_ROOT}/usb_descriptors.c
    ${MSTACK_ROOT}/usb/src/usb.c
    ${MSTACK_ROOT}/usb/src/usb_cdc.c
  )
endif()

# XIP in program flash (KSEG0 0x9D000000), data/bss in RAM (0x80000000).
set(SOC_LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker.ld CACHE INTERNAL "")
