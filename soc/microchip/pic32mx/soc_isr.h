/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_

/* Read INTSTAT.VEC<5:0> (DS60001156K Register 7-2). The datasheet scopes
 * INTSTAT.VEC to single-vector mode, but MX795F512L presents the active
 * vector in MVEC mode as well. isr.S invokes this macro after
 * STORE_CALLER_SAVED(): loading the vector into a0 earlier would corrupt
 * the interrupted thread's saved a0.
 */
.macro SOC_IRQ_VECTOR reg, tmp
	la	\tmp, 0xbf881010	/* INTSTAT */
	lw	\tmp, 0(\tmp)
	andi	\reg, \tmp, 0x3f	/* VEC */
.endm

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_ */
