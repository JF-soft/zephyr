/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_

/* The EIC vector table in vector.S loads the vector number into a0 before
 * jumping to __isr_vec, so the Zephyr IRQ number is already in \reg.
 * INTSTAT.VEC is only valid in single-vector mode (DS60001156K Register 7-2,
 * Note 1); do not read it in MVEC mode.
 */
.macro SOC_IRQ_VECTOR reg, tmp
	/* \reg already holds the EIC vector number from vector.S. */
.endm

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_ISR_H_ */
