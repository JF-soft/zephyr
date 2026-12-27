/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal XC32 compatibility header so M-Stack (Apache-2.0) compiles with
 * the GCC of the Zephyr SDK against the local PIC32MX795F512L SFR shim.
 * No external Microchip headers are required.
 */

#ifndef ZEPHYR_PIC32MX_MSTACK_XC_H_
#define ZEPHYR_PIC32MX_MSTACK_XC_H_

#define __XC32__ 1

#include <stdint.h>
#include "pic32mx_sfr.h"

/* KSEG0/KSEG1 virtual -> physical address for U1BDTP1/U1BDTP2/U1BDTP3.
 * M-Stack uses this to load the 512-byte aligned BDT base into the USB OTG
 * registers. */
#define KVA_TO_PA(a) ((uint32_t)(a) & 0x1fffffffU)

/* XC32 provides min()/max() macros used by M-Stack's CDC class driver. */
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))

#endif /* ZEPHYR_PIC32MX_MSTACK_XC_H_ */
