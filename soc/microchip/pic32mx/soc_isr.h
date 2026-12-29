/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_

/* Read the EIC interrupt vector presented by the PIC32MX interrupt
 * controller (INTSTAT.VEC, DS60001108H Register 8-3). Uses tmp to hold
 * the INTSTAT address and its loaded value, leaving reg with VEC<5:0>.
 */
.macro SOC_IRQ_VECTOR reg, tmp
	la	\tmp, 0xbf881010	/* INTSTAT */
	lw	\tmp, 0(\tmp)
	andi	\reg, \tmp, 0x3f	/* VEC */
.endm

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_ */
