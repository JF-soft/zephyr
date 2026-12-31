/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_IRQ_H_
#define ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_IRQ_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Zephyr IRQ numbers on PIC32MX are EIC Vector Numbers from DS60001156K
 * Table 7-1, not Microchip IRQ Numbers: they diverge from vector 23 onwards
 * (USB is IRQ 57 / vector 45, ETH is IRQ 60 / vector 48). MX795F512L
 * implements vectors 0..48; INTSTAT.VEC<5:0> limits the field to 64.
 */
#define PIC32MX_NUM_VECTORS     49U
#define PIC32MX_MAX_IPC_PRIO    7U

void z_soc_irq_enable(unsigned int vector);
void z_soc_irq_disable(unsigned int vector);
int z_soc_irq_is_enabled(unsigned int vector);
int z_soc_irq_priority_set(unsigned int vector, unsigned int priority);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_SOC_MICROCHIP_PIC32MX_SOC_IRQ_H_ */
