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

zephyr_include_directories(${CMAKE_CURRENT_SOURCE_DIR})

zephyr_sources(vector.S)
zephyr_sources_ifdef(CONFIG_MIPS_EIC pic32mx_irq.c)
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

  if(CONFIG_PIC32MX_USB_SOF_JITTER)
    zephyr_compile_definitions(START_OF_FRAME_CALLBACK=pic32mx_usb_sof_isr)
  endif()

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

if(CONFIG_PIC32MX_OWN_BOOTLOADER)
  set(boot_stub_src ${CMAKE_CURRENT_SOURCE_DIR}/boot_stub.S)
  set(boot_stub_ld ${CMAKE_CURRENT_SOURCE_DIR}/boot_stub.ld)
  set(boot_stub_obj ${CMAKE_CURRENT_BINARY_DIR}/boot_stub.o)
  set(boot_stub_elf ${CMAKE_CURRENT_BINARY_DIR}/boot_stub.elf)
  set(boot_stub_hex ${CMAKE_CURRENT_BINARY_DIR}/boot_stub.hex)
  get_filename_component(boot_image_dir ${PROJECT_BINARY_DIR}/${KERNEL_ELF_NAME} DIRECTORY)
  set(boot_image_hex ${boot_image_dir}/zephyr_boot.hex)

  add_custom_command(
    OUTPUT ${boot_stub_hex}
    COMMAND ${CMAKE_C_COMPILER} -EL -march=mips32r2 -mabi=32 -msoft-float
            -G0 -mno-gpopt -fno-pic -nostdlib -nostartfiles
            -c ${boot_stub_src} -o ${boot_stub_obj}
    COMMAND ${CMAKE_C_COMPILER} -EL -march=mips32r2 -mabi=32 -msoft-float
            -G0 -mno-gpopt -fno-pic -nostdlib -nostartfiles
            -Wl,-T,${boot_stub_ld} ${boot_stub_obj} -o ${boot_stub_elf}
    COMMAND ${CMAKE_OBJCOPY} -O ihex -j .boot_reset -j .boot_excpt ${boot_stub_elf} ${boot_stub_hex}
    DEPENDS ${boot_stub_src} ${boot_stub_ld}
    VERBATIM
  )

  set(devcfg_args --soc ${CONFIG_SOC})
  if(CONFIG_PIC32MX_DEVCFG_ALLOW_LOCK_BITS)
    list(APPEND devcfg_args --allow-lock-bits)
  endif()
  if(CONFIG_PIC32MX_DEVCFG_RAW)
    list(APPEND devcfg_args
      --devcfg 0 ${CONFIG_PIC32MX_DEVCFG0}
      --devcfg 1 ${CONFIG_PIC32MX_DEVCFG1}
      --devcfg 2 ${CONFIG_PIC32MX_DEVCFG2}
      --devcfg 3 ${CONFIG_PIC32MX_DEVCFG3})
  else()
    if(CONFIG_PIC32MX_ETH_PINS_DEFAULT)
      set(fethio 1)
    else()
      set(fethio 0)
    endif()
    if(CONFIG_PIC32MX_ETH_MII)
      set(fmii_en 1)
    else()
      set(fmii_en 0)
    endif()
    if(CONFIG_PIC32MX_USB_PLL)
      set(upll_en 0)
      set(upllidiv 1)
    else()
      set(upll_en 1)
      set(upllidiv 1)
    endif()
    if(CONFIG_PIC32MX_DEBUG_DISABLED)
      set(debug 3)
    else()
      set(debug 2)
    endif()
    list(APPEND devcfg_args
      --field DEBUG ${debug}
      --field FNOSC ${CONFIG_PIC32MX_OSC_FNOSC}
      --field POSCMOD ${CONFIG_PIC32MX_OSC_POSCMOD}
      --field FPLLIDIV ${CONFIG_PIC32MX_OSC_FPLLIDIV}
      --field FPLLODIV ${CONFIG_PIC32MX_OSC_FPLLODIV}
      --field FPBDIV ${CONFIG_PIC32MX_OSC_FPBDIV}
      --field UPLLEN ${upll_en}
      --field UPLLIDIV ${upllidiv}
      --field FETHIO ${fethio}
      --field FMIIEN ${fmii_en})
  endif()

  add_custom_command(
    OUTPUT ${boot_image_hex}
    COMMAND ${PYTHON_EXECUTABLE} ${ZEPHYR_BASE}/scripts/pic32mx_devcfg.py
            -i ${boot_stub_hex}
            --entry-elf ${PROJECT_BINARY_DIR}/${KERNEL_ELF_NAME}
            ${devcfg_args}
            --output ${boot_image_hex}
    DEPENDS ${boot_stub_hex} ${ZEPHYR_BASE}/scripts/pic32mx_devcfg.py zephyr_final
    VERBATIM
  )
  add_custom_target(pic32mx_boot_image ALL DEPENDS ${boot_image_hex})
endif()
