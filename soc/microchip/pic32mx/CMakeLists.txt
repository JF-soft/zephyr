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

zephyr_include_directories(.)

# XIP in program flash (KSEG0 0x9D000000), data/bss in RAM (0x80000000).
set(SOC_LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker.ld CACHE INTERNAL "")
