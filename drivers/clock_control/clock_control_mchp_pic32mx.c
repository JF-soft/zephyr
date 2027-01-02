/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX clock control (DS61112F Register 6-1, OSCCON). Provides SYSCLK,
 * PBCLK and the 48 MHz USB PLL clock through the clock_control API.
 * SYSCLK is derived from the CPU node's clock-frequency; PBCLK divides it
 * at runtime by (1 << OSCCON.PBDIV<20:19>).
 */

#define DT_DRV_COMPAT microchip_pic32mx_clock

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/devicetree.h>

#include <zephyr/dt-bindings/clock/mchp_pic32mx_clock.h>
#include <pic32mx_regs.h>

#define PIC32MX_SYSCLK_HZ DT_PROP(DT_PATH(cpus, cpu_0), clock_frequency)
/* DEVCFG2=0xFFF879D9: UPLLEN=0, UPLLIDIV=/2 from 8 MHz XTAL -> 48 MHz. */
#define PIC32MX_USBCLK_HZ 48000000U

struct clock_control_pic32mx_config {
	uint32_t reg;
};

static int clock_control_pic32mx_on(const struct device *dev,
				    clock_control_subsys_t sys)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(sys);

	return 0;
}

static int clock_control_pic32mx_off(const struct device *dev,
				     clock_control_subsys_t sys)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(sys);

	return -ENOTSUP;
}

static enum clock_control_status clock_control_pic32mx_get_status(
	const struct device *dev, clock_control_subsys_t sys)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(sys);

	return CLOCK_CONTROL_STATUS_ON;
}

static int clock_control_pic32mx_get_rate(const struct device *dev,
					  clock_control_subsys_t sys,
					  uint32_t *rate)
{
	const struct clock_control_pic32mx_config *cfg = dev->config;
	uint32_t pbdiv;

	switch ((uintptr_t)sys) {
	case PIC32MX_CLK_SYSCLK:
		*rate = PIC32MX_SYSCLK_HZ;
		return 0;
	case PIC32MX_CLK_PBCLK:
		pbdiv = (PIC32MX_REG(cfg->reg) & OSCCON_PBDIV_MASK) >>
			OSCCON_PBDIV_SHIFT;
		*rate = PIC32MX_SYSCLK_HZ >> pbdiv;
		return 0;
	case PIC32MX_CLK_USBCLK:
		*rate = PIC32MX_USBCLK_HZ;
		return 0;
	default:
		return -EINVAL;
	}
}

static DEVICE_API(clock_control, clock_control_pic32mx_api) = {
	.on = clock_control_pic32mx_on,
	.off = clock_control_pic32mx_off,
	.get_status = clock_control_pic32mx_get_status,
	.get_rate = clock_control_pic32mx_get_rate,
};

#define CLOCK_CONTROL_PIC32MX_INIT(inst) \
	static const struct clock_control_pic32mx_config config_##inst = { \
		.reg = DT_INST_REG_ADDR(inst), \
	}; \
 \
	DEVICE_DT_INST_DEFINE(inst, NULL, NULL, NULL, &config_##inst,	\
			      PRE_KERNEL_1,				\
			      CONFIG_CLOCK_CONTROL_INIT_PRIORITY, \
			      &clock_control_pic32mx_api);

DT_INST_FOREACH_STATUS_OKAY(CLOCK_CONTROL_PIC32MX_INIT)
