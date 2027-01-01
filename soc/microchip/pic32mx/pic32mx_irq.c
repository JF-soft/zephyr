/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX EIC interrupt enable and priority registers. Vector numbers follow
 * DS60001156K Table 7-1; register addresses are absolute KSEG1 to avoid
 * truncated immediates in MIPS GCC volatile stores.
 */

#include <errno.h>
#include <stdint.h>

#include <soc_irq.h>
#include <pic32mx_regs.h>

/* INTSTAT.VEC<5:0> limits the EIC vector number to 64. */
BUILD_ASSERT(CONFIG_NUM_IRQS <= 64, "PIC32MX EIC supports at most 64 vectors");

/* IEC bit mask for each EIC vector: 0..25 in IEC0, 26..48 in IEC1 and
 * 49..51 in IEC2 (DS60001156K Table 7-1). Sources sharing one vector
 * (e.g. SPI1E/RX/TX at vector 23) occupy consecutive bits in the same
 * register and belong to the same Zephyr IRQ.
 */
static const uint32_t iec0_masks[26] = {
	BIT(0), BIT(1), BIT(2), BIT(3), BIT(4), BIT(5), BIT(6), BIT(7),
	BIT(8), BIT(9), BIT(10), BIT(11), BIT(12), BIT(13), BIT(14), BIT(15),
	BIT(16), BIT(17), BIT(18), BIT(19), BIT(20), BIT(21), BIT(22),
	BIT(23) | BIT(24) | BIT(25),
	BIT(26) | BIT(27) | BIT(28),
	BIT(29) | BIT(30) | BIT(31),
};

static const uint32_t iec1_masks[23] = {
	BIT(0), BIT(1), BIT(2), BIT(3), BIT(4),
	BIT(5) | BIT(6) | BIT(7),
	BIT(8) | BIT(9) | BIT(10),
	BIT(11) | BIT(12) | BIT(13),
	BIT(14), BIT(15), BIT(16), BIT(17), BIT(18), BIT(19), BIT(20),
	BIT(21), BIT(22), BIT(23), BIT(24), BIT(25), BIT(26), BIT(27),
	BIT(28),
};

static const uint32_t iec2_masks[3] = {
	BIT(3) | BIT(4) | BIT(5),   /* U4E/U4RX/U4TX, vector 49 */
	BIT(6) | BIT(7) | BIT(8),   /* U6E/U6RX/U6TX, vector 50 */
	BIT(9) | BIT(10) | BIT(11), /* U5E/U5RX/U5TX, vector 51 */
};

static const uint32_t ipc_clr[13] = {
	PIC32MX_IPC0CLR, PIC32MX_IPC1CLR, PIC32MX_IPC2CLR, PIC32MX_IPC3CLR,
	PIC32MX_IPC4CLR, PIC32MX_IPC5CLR, PIC32MX_IPC6CLR, PIC32MX_IPC7CLR,
	PIC32MX_IPC8CLR, PIC32MX_IPC9CLR, PIC32MX_IPC10CLR, PIC32MX_IPC11CLR,
	PIC32MX_IPC12CLR,
};

static const uint32_t ipc_set[13] = {
	PIC32MX_IPC0SET, PIC32MX_IPC1SET, PIC32MX_IPC2SET, PIC32MX_IPC3SET,
	PIC32MX_IPC4SET, PIC32MX_IPC5SET, PIC32MX_IPC6SET, PIC32MX_IPC7SET,
	PIC32MX_IPC8SET, PIC32MX_IPC9SET, PIC32MX_IPC10SET, PIC32MX_IPC11SET,
	PIC32MX_IPC12SET,
};

void z_soc_irq_enable(unsigned int vector)
{
	if (vector < ARRAY_SIZE(iec0_masks)) {
		PIC32MX_REG(PIC32MX_IEC0SET) = iec0_masks[vector];
	} else if (vector < 49U) {
		PIC32MX_REG(PIC32MX_IEC1SET) = iec1_masks[vector - 26U];
	} else if (vector < PIC32MX_NUM_VECTORS) {
		PIC32MX_REG(PIC32MX_IEC2SET) = iec2_masks[vector - 49U];
	}
}

void z_soc_irq_disable(unsigned int vector)
{
	if (vector < ARRAY_SIZE(iec0_masks)) {
		PIC32MX_REG(PIC32MX_IEC0CLR) = iec0_masks[vector];
	} else if (vector < 49U) {
		PIC32MX_REG(PIC32MX_IEC1CLR) = iec1_masks[vector - 26U];
	} else if (vector < PIC32MX_NUM_VECTORS) {
		PIC32MX_REG(PIC32MX_IEC2CLR) = iec2_masks[vector - 49U];
	}
}

int z_soc_irq_is_enabled(unsigned int vector)
{
	uint32_t reg;
	uint32_t mask;

	if (vector < ARRAY_SIZE(iec0_masks)) {
		reg = PIC32MX_IEC0;
		mask = iec0_masks[vector];
	} else if (vector < 49U) {
		reg = PIC32MX_IEC1;
		mask = iec1_masks[vector - 26U];
	} else if (vector < PIC32MX_NUM_VECTORS) {
		reg = PIC32MX_IEC2;
		mask = iec2_masks[vector - 49U];
	} else {
		return 0;
	}

	return (PIC32MX_REG(reg) & mask) != 0U;
}

int z_soc_irq_priority_set(unsigned int vector, unsigned int priority)
{
	uint32_t shift;
	uint32_t mask;
	uint32_t idx;

	if ((vector >= PIC32MX_NUM_VECTORS) || (priority == 0U) ||
	    (priority > PIC32MX_MAX_IPC_PRIO)) {
		return -EINVAL;
	}

	idx = vector / 4U;
	shift = PIC32MX_IPC_PRIO_SHIFT_FOR(vector);
	mask = PIC32MX_IPC_PRIO_MASK << (shift - PIC32MX_IPC_PRIO_SHIFT);

	PIC32MX_REG(ipc_clr[idx]) = mask;
	PIC32MX_REG(ipc_set[idx]) = (priority << shift) & mask;
	return 0;
}
