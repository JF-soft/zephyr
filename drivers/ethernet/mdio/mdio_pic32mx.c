/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * MDIO (MIIM) controller driver for PIC32MX795F512L.
 * Register facts: pic32mx_regs.h, DS61155A §35.4.6 and §35.4.10.
 */

#define DT_DRV_COMPAT microchip_pic32mx_mdio

#include <zephyr/device.h>
#include <zephyr/drivers/mdio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <pic32mx_regs.h>

static int mdio_pic32mx_wait_idle(void)
{
	uint32_t timeout = 100000;

	while ((PIC32MX_REG(PIC32MX_EMAC1MIND) & EMAC1MIND_MIIMBUSY) != 0U) {
		if (--timeout == 0U) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}

	return 0;
}

static int mdio_pic32mx_read(const struct device *dev, uint8_t prtad,
			     uint8_t regad, uint16_t *data)
{
	int ret;
	uint32_t timeout = 100000;

	ARG_UNUSED(dev);

	ret = mdio_pic32mx_wait_idle();
	if (ret < 0) {
		return ret;
	}

	PIC32MX_REG(PIC32MX_EMAC1MADR) = ((uint32_t)prtad << 5) | regad;
	PIC32MX_REG(PIC32MX_EMAC1MCMD) = EMAC1MCMD_READ;

	/* MIIMBUSY asserts three SYSCLK cycles after READ is set. */
	k_busy_wait(1);
	while ((PIC32MX_REG(PIC32MX_EMAC1MIND) & EMAC1MIND_MIIMBUSY) == 0U) {
		if (--timeout == 0U) {
			PIC32MX_REG(PIC32MX_EMAC1MCMD) = 0;
			return -ETIMEDOUT;
		}
	}

	ret = mdio_pic32mx_wait_idle();
	PIC32MX_REG(PIC32MX_EMAC1MCMD) = 0;
	if (ret < 0) {
		return ret;
	}
	if ((PIC32MX_REG(PIC32MX_EMAC1MIND) & EMAC1MIND_NOTVALID) != 0U) {
		return -EIO;
	}

	*data = (uint16_t)(PIC32MX_REG(PIC32MX_EMAC1MRDD) & 0xffffU);
	return 0;
}

static int mdio_pic32mx_write(const struct device *dev, uint8_t prtad,
			      uint8_t regad, uint16_t data)
{
	int ret;

	ARG_UNUSED(dev);

	ret = mdio_pic32mx_wait_idle();
	if (ret < 0) {
		return ret;
	}

	PIC32MX_REG(PIC32MX_EMAC1MADR) = ((uint32_t)prtad << 5) | regad;
	PIC32MX_REG(PIC32MX_EMAC1MWTD) = data;

	return mdio_pic32mx_wait_idle();
}

static int mdio_pic32mx_init(const struct device *dev)
{
	uint32_t timeout = 100000;

	ARG_UNUSED(dev);

	/* Enable the Ethernet module and release MACMII/RMII/MIIM resets
	 * (EMAC1CFG1.SOFTRESET defaults to 1 at POR, DS61155A §35.4.10). */
	PIC32MX_REG(PIC32MX_ETHCON1_CLR) =
		ETHCON1_ON | ETHCON1_TXRTS | ETHCON1_RXEN;

	while ((PIC32MX_REG(PIC32MX_ETHSTAT_A) & ETHSTAT_ETHBUSY) != 0U) {
		if (--timeout == 0U) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}
	PIC32MX_REG(PIC32MX_ETHCON1_SET) = ETHCON1_ON;
	PIC32MX_REG(PIC32MX_EMAC1CFG1_SET) = EMAC1CFG1_SOFTRESET;
	PIC32MX_REG(PIC32MX_EMAC1CFG1_CLR) = EMAC1CFG1_SOFTRESET;
	PIC32MX_REG(PIC32MX_EMAC1SUPP_SET) =
		EMAC1SUPP_RESETRMII | EMAC1SUPP_SPEEDRMII;
	PIC32MX_REG(PIC32MX_EMAC1SUPP_CLR) = EMAC1SUPP_RESETRMII;
	PIC32MX_REG(PIC32MX_EMAC1MCFG_SET) = EMAC1MCFG_RESETMGMT;
	PIC32MX_REG(PIC32MX_EMAC1MCFG_CLR) = EMAC1MCFG_RESETMGMT;
	PIC32MX_REG(PIC32MX_EMAC1MCMD) = 0;
	/* PIC32MX-FIX-2: checked, no change needed. CLKSEL<5:2>=1000 selects
	 * SYSCLK/40 = 2 MHz (DS60001156K Table 25-7); the MIIM clock does not
	 * depend on PBCLK, and neither does USB (UPLL/SYSCLK directly). Do not
	 * "fix" these when correcting the FPBDIV/PBCLK comments.
	 */
	PIC32MX_REG(PIC32MX_EMAC1MCFG) = EMAC1MCFG_CLKSEL_DIV40;

	return 0;
}

static const struct mdio_driver_api mdio_pic32mx_driver_api = {
	.read = mdio_pic32mx_read,
	.write = mdio_pic32mx_write,
};

#define MDIO_PIC32MX_INIT(inst)						\
	DEVICE_DT_INST_DEFINE(inst,					\
			      mdio_pic32mx_init, NULL,			\
			      NULL, NULL,					\
			      PRE_KERNEL_1, CONFIG_MDIO_INIT_PRIORITY,	\
			      &mdio_pic32mx_driver_api);

DT_INST_FOREACH_STATUS_OKAY(MDIO_PIC32MX_INIT)
