/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * MDIO (MIIM) controller driver for PIC32MX795F512L.
 * Register facts: DS61155A §35.4.6 and Table 35-1.
 */

#define DT_DRV_COMPAT microchip_pic32mx_mdio

#include <zephyr/device.h>
#include <zephyr/drivers/mdio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#define ETHCON1       0xBF889000
#define ETHCON1_CLR   0xBF889004
#define ETHCON1_SET   0xBF889008
#define ETHCON1_ON    BIT(15)
#define ETHCON1_TXRTS BIT(9)
#define ETHCON1_RXEN  BIT(8)
#define ETHSTAT       0xBF8890E0
#define ETHSTAT_BUSY  BIT(7)

#define EMAC1CFG1     0xBF889200
#define EMAC1CFG1_SET 0xBF889208
#define EMAC1CFG1_CLR 0xBF889204
#define EMAC1CFG1_SOFTRESET BIT(15)

#define EMAC1SUPP     0xBF889260
#define EMAC1SUPP_SET 0xBF889268
#define EMAC1SUPP_CLR 0xBF889264
#define EMAC1SUPP_RESETRMII BIT(11)
#define EMAC1SUPP_SPEEDRMII BIT(8)

/* Offsets from EMAC1MCFG (0xBF889280) */
#define EMAC1MCFG_SET 0x08
#define EMAC1MCFG_CLR 0x04
#define EMAC1MCFG_OFF 0x00
#define EMAC1MCMD_OFF 0x10
#define EMAC1MADR_OFF 0x20
#define EMAC1MWTD_OFF 0x30
#define EMAC1MRDD_OFF 0x40
#define EMAC1MIND_OFF 0x50

#define EMAC1MCFG_RESETMGMT    BIT(15)
#define EMAC1MCFG_CLKSEL_DIV40 (8 << 2) /* 80 MHz / 40 = 2 MHz <= 2.5 MHz */
#define EMAC1MCMD_READ         BIT(0)
#define EMAC1MIND_MIIMBUSY     BIT(0)
#define EMAC1MIND_NOTVALID     BIT(2)

struct mdio_pic32mx_config {
	uint32_t base;
};

static volatile uint32_t *mdio_reg(const struct device *dev, uint32_t offset)
{
	const struct mdio_pic32mx_config *config = dev->config;

	return (volatile uint32_t *)(config->base + offset);
}

static int mdio_pic32mx_wait_idle(const struct device *dev)
{
	uint32_t timeout = 100000;

	while ((*mdio_reg(dev, EMAC1MIND_OFF) & EMAC1MIND_MIIMBUSY) != 0U) {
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

	ret = mdio_pic32mx_wait_idle(dev);
	if (ret < 0) {
		return ret;
	}

	*mdio_reg(dev, EMAC1MADR_OFF) = ((uint32_t)prtad << 5) | regad;
	*mdio_reg(dev, EMAC1MCMD_OFF) = EMAC1MCMD_READ;

	/* MIIMBUSY asserts three SYSCLK cycles after READ is set. */
	k_busy_wait(1);

	while ((*mdio_reg(dev, EMAC1MIND_OFF) & EMAC1MIND_MIIMBUSY) == 0U) {
		if (--timeout == 0U) {
			*mdio_reg(dev, EMAC1MCMD_OFF) = 0;
			return -ETIMEDOUT;
		}
	}

	ret = mdio_pic32mx_wait_idle(dev);
	*mdio_reg(dev, EMAC1MCMD_OFF) = 0;
	if (ret < 0) {
		return ret;
	}
	if ((*mdio_reg(dev, EMAC1MIND_OFF) & EMAC1MIND_NOTVALID) != 0U) {
		return -EIO;
	}

	*data = (uint16_t)(*mdio_reg(dev, EMAC1MRDD_OFF) & 0xffffU);
	return 0;
}

static int mdio_pic32mx_write(const struct device *dev, uint8_t prtad,
			      uint8_t regad, uint16_t data)
{
	int ret;

	ret = mdio_pic32mx_wait_idle(dev);
	if (ret < 0) {
		return ret;
	}

	*mdio_reg(dev, EMAC1MADR_OFF) = ((uint32_t)prtad << 5) | regad;
	*mdio_reg(dev, EMAC1MWTD_OFF) = data;

	return mdio_pic32mx_wait_idle(dev);
}

static int mdio_pic32mx_init(const struct device *dev)
{
	volatile uint32_t *ethcon1_clr = (volatile uint32_t *)ETHCON1_CLR;
	volatile uint32_t *ethcon1_set = (volatile uint32_t *)ETHCON1_SET;
	volatile uint32_t *ethstat = (volatile uint32_t *)ETHSTAT;
	volatile uint32_t *cfg1_set = (volatile uint32_t *)EMAC1CFG1_SET;
	volatile uint32_t *cfg1_clr = (volatile uint32_t *)EMAC1CFG1_CLR;
	volatile uint32_t *supp_set = (volatile uint32_t *)EMAC1SUPP_SET;
	volatile uint32_t *supp_clr = (volatile uint32_t *)EMAC1SUPP_CLR;
	uint32_t timeout = 100000;

	/* DS61155A §35.4.10: power-cycle the controller, then release the
	 * MACMII, RMII and MIIM resets (SOFTRESET defaults to 1 at POR). */
	*ethcon1_clr = ETHCON1_ON | ETHCON1_TXRTS | ETHCON1_RXEN;
	while ((*ethstat & ETHSTAT_BUSY) != 0U) {
		if (--timeout == 0U) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}
	*ethcon1_set = ETHCON1_ON;
	*cfg1_set = EMAC1CFG1_SOFTRESET;
	*cfg1_clr = EMAC1CFG1_SOFTRESET;
	*supp_set = EMAC1SUPP_RESETRMII | EMAC1SUPP_SPEEDRMII;
	*supp_clr = EMAC1SUPP_RESETRMII;
	*mdio_reg(dev, EMAC1MCFG_SET) = EMAC1MCFG_RESETMGMT;
	*mdio_reg(dev, EMAC1MCFG_CLR) = EMAC1MCFG_RESETMGMT;
	*mdio_reg(dev, EMAC1MCMD_OFF) = 0;
	*mdio_reg(dev, EMAC1MCFG_OFF) = EMAC1MCFG_CLKSEL_DIV40;

	return 0;
}

static const struct mdio_driver_api mdio_pic32mx_driver_api = {
	.read = mdio_pic32mx_read,
	.write = mdio_pic32mx_write,
};

#define MDIO_PIC32MX_INIT(inst)						\
	static const struct mdio_pic32mx_config				\
		mdio_pic32mx_config_##inst = {				\
			.base = DT_INST_REG_ADDR(inst),			\
		};								\
										\
	DEVICE_DT_INST_DEFINE(inst,					\
			      mdio_pic32mx_init, NULL,			\
			      NULL, &mdio_pic32mx_config_##inst,		\
			      PRE_KERNEL_1, CONFIG_MDIO_INIT_PRIORITY,	\
			      &mdio_pic32mx_driver_api);

DT_INST_FOREACH_STATUS_OKAY(MDIO_PIC32MX_INIT)
