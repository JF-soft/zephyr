/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX795F512L USB OTG SFR addresses (KSEG1). Only the registers used by
 * M-Stack in polling CDC ACM mode are defined here.
 */

#include <zephyr/toolchain.h>

.globl U1IR
.equ U1IR, 0xBF885200
.globl U1EIR
.equ U1EIR, 0xBF885220
.globl U1IE
.equ U1IE, 0xBF885210
.globl U1EIE
.equ U1EIE, 0xBF885230
.globl U1STAT
.equ U1STAT, 0xBF885240
.globl U1CON
.equ U1CON, 0xBF885250
.globl U1ADDR
.equ U1ADDR, 0xBF885260
.globl U1BDTP1
.equ U1BDTP1, 0xBF885270
.globl U1BDTP2
.equ U1BDTP2, 0xBF8852C0
.globl U1BDTP3
.equ U1BDTP3, 0xBF8852D0
.globl U1CNFG1
.equ U1CNFG1, 0xBF8852E0
.globl U1OTGCON
.equ U1OTGCON, 0xBF885070
.globl U1PWRC
.equ U1PWRC, 0xBF885080
.globl U1EP0
.equ U1EP0, 0xBF885300
.globl IFS1
.equ IFS1, 0xBF881040
.globl IEC1
.equ IEC1, 0xBF881070
