/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_

/* Read the EIC interrupt vector presented by the PIC32MX interrupt
 * controller (INTSTAT.VEC<5:0>, DS60001156K Register 7-2). DS61108E
 * recommends INTSTAT.VEC for single-vector mode, but on MX795F512L it
 * returns the active vector in multi-vector mode as well (verified with
 * USB, Ethernet, Timer1 and nested timers). isr.S calls this macro after
 * STORE_CALLER_SAVED(), so the interrupted thread's a0 is preserved;
 * loading a vector number earlier in vector.S would corrupt that ESF slot
 * and break the interrupted thread on eret.
 */
.macro SOC_IRQ_VECTOR reg, tmp
	la	\tmp, 0xbf881010	/* INTSTAT */
	lw	\tmp, 0(\tmp)
	andi	\reg, \tmp, 0x3f	/* VEC */
.endm

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_ */
