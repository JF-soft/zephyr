/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_TIMER_MIPS_CP0_TIMER_H_
#define ZEPHYR_DRIVERS_TIMER_MIPS_CP0_TIMER_H_

#include <zephyr/toolchain.h>
#include <mips/mipsregs.h>

/* Shared CP0 Count/Compare accessors for MIPS system timer drivers. */
static ALWAYS_INLINE uint32_t mips_cp0_count(void)
{
	return _mips_read_32bit_c0_register(CP0_COUNT);
}

static ALWAYS_INLINE void mips_cp0_compare_set(uint32_t compare)
{
	_mips_write_32bit_c0_register(CP0_COMPARE, compare);
}

#endif /* ZEPHYR_DRIVERS_TIMER_MIPS_CP0_TIMER_H_ */
