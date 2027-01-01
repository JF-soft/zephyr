/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * MDIO (MIIM) controller driver for PIC32MX795F512L.
 * Register offsets: DS61155A §35.4.6 and §35.4.10; absolute addresses are
 * derived from the mdio0 and eth0 devicetree nodes.
 */

#define DT_DRV_COMPAT microchip_pic32mx_mdio

#include <zephyr/device.h>
#include <zephyr/drivers/mdio.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <pic32mx_regs.h>

#define ETH_NODE DT_NODELABEL(eth0)

struct mdio_pic32mx_config {
	uint32_t emac1mcfg;
	uint32_t emac1mcfg_set;
	uint32_t emac1mcfg_clr;
	uint32_t emac1mcmd;
	uint32_t emac1madr;
	uint32_t emac1mwtd;
	uint32_t emac1mrdd;
	uint32_t emac1mind;
	uint32_t ethcon1_clr;
	uint32_t ethcon1_set;
	uint32_t ethstat;
	uint32_t emac1cfg1_set;
	uint32_t emac1cfg1_clr;
	uint32_t emac1supp_set;
	uint32_t emac1supp_clr;
};

static int mdio_pic32mx_wait_idle(const struct mdio_pic32mx_config *cfg)
{
	uint32_t timeout = 100000;

	while ((PIC32MX_REG(cfg->emac1mind) & EMAC1MIND_MIIMBUSY) != 0U) {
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
	const struct mdio_pic32mx_config *cfg = dev->config;
	int ret;
	uint32_t timeout = 100000;

	ret = mdio_pic32mx_wait_idle(cfg);
	if (ret < 0) {
		return ret;
	}

	PIC32MX_REG(cfg->emac1madr) = ((uint32_t)prtad << 5) | regad;
	PIC32MX_REG(cfg->emac1mcmd) = EMAC1MCMD_READ;

	/* MIIMBUSY asserts three SYSCLK cycles after READ is set. */
	k_busy_wait(1);
	while ((PIC32MX_REG(cfg->emac1mind) & EMAC1MIND_MIIMBUSY) == 0U) {
		if (--timeout == 0U) {
			PIC32MX_REG(cfg->emac1mcmd) = 0;
			return -ETIMEDOUT;
		}
	}

	ret = mdio_pic32mx_wait_idle(cfg);
	PIC32MX_REG(cfg->emac1mcmd) = 0;
	if (ret < 0) {
		return ret;
	}
	if ((PIC32MX_REG(cfg->emac1mind) & EMAC1MIND_NOTVALID) != 0U) {
		return -EIO;
	}

	*data = (uint16_t)(PIC32MX_REG(cfg->emac1mrdd) & 0xffffU);
	return 0;
}

static int mdio_pic32mx_write(const struct device *dev, uint8_t prtad,
			      uint8_t regad, uint16_t data)
{
	const struct mdio_pic32mx_config *cfg = dev->config;
	int ret;

	ret = mdio_pic32mx_wait_idle(cfg);
	if (ret < 0) {
		return ret;
	}

	PIC32MX_REG(cfg->emac1madr) = ((uint32_t)prtad << 5) | regad;
	PIC32MX_REG(cfg->emac1mwtd) = data;

	return mdio_pic32mx_wait_idle(cfg);
}

static int mdio_pic32mx_init(const struct device *dev)
{
	const struct mdio_pic32mx_config *cfg = dev->config;
	uint32_t timeout = 100000;

	/* Enable the Ethernet module and release MACMII/RMII/MIIM resets
	 * (EMAC1CFG1.SOFTRESET defaults to 1 at POR, DS61155A §35.4.10). */
	PIC32MX_REG(cfg->ethcon1_clr) =
		ETHCON1_ON | ETHCON1_TXRTS | ETHCON1_RXEN;

	while ((PIC32MX_REG(cfg->ethstat) & ETHSTAT_ETHBUSY) != 0U) {
		if (--timeout == 0U) {
			return -ETIMEDOUT;
		}
		k_busy_wait(1);
	}
	PIC32MX_REG(cfg->ethcon1_set) = ETHCON1_ON;
	PIC32MX_REG(cfg->emac1cfg1_set) = EMAC1CFG1_SOFTRESET;
	PIC32MX_REG(cfg->emac1cfg1_clr) = EMAC1CFG1_SOFTRESET;
	PIC32MX_REG(cfg->emac1supp_set) =
		EMAC1SUPP_RESETRMII | EMAC1SUPP_SPEEDRMII;
	PIC32MX_REG(cfg->emac1supp_clr) = EMAC1SUPP_RESETRMII;
	PIC32MX_REG(cfg->emac1mcfg_set) = EMAC1MCFG_RESETMGMT;
	PIC32MX_REG(cfg->emac1mcfg_clr) = EMAC1MCFG_RESETMGMT;
	PIC32MX_REG(cfg->emac1mcmd) = 0;
	PIC32MX_REG(cfg->emac1mcfg) = EMAC1MCFG_CLKSEL_DIV40;

	return 0;
}

static const struct mdio_driver_api mdio_pic32mx_driver_api = {
	.read = mdio_pic32mx_read,
	.write = mdio_pic32mx_write,
};

#define MDIO_PIC32MX_INIT(inst)						\
	static const struct mdio_pic32mx_config config_##inst = {	\
		.emac1mcfg = DT_INST_REG_ADDR(inst) + 0x000U,		\
		.emac1mcfg_set = DT_INST_REG_ADDR(inst) + 0x008U,	\
		.emac1mcfg_clr = DT_INST_REG_ADDR(inst) + 0x004U,	\
		.emac1mcmd = DT_INST_REG_ADDR(inst) + 0x010U,		\
		.emac1madr = DT_INST_REG_ADDR(inst) + 0x020U,		\
		.emac1mwtd = DT_INST_REG_ADDR(inst) + 0x030U,		\
		.emac1mrdd = DT_INST_REG_ADDR(inst) + 0x040U,		\
		.emac1mind = DT_INST_REG_ADDR(inst) + 0x050U,		\
		.ethcon1_clr = DT_REG_ADDR(ETH_NODE) + 0x004U,		\
		.ethcon1_set = DT_REG_ADDR(ETH_NODE) + 0x008U,		\
		.ethstat = DT_REG_ADDR(ETH_NODE) + 0x0E0U,		\
		.emac1cfg1_set = DT_REG_ADDR(ETH_NODE) + 0x208U,	\
		.emac1cfg1_clr = DT_REG_ADDR(ETH_NODE) + 0x204U,	\
		.emac1supp_set = DT_REG_ADDR(ETH_NODE) + 0x268U,	\
		.emac1supp_clr = DT_REG_ADDR(ETH_NODE) + 0x264U,	\
	};								\
									\
	DEVICE_DT_INST_DEFINE(inst, mdio_pic32mx_init, NULL,		\
			      NULL, &config_##inst,			\
			      PRE_KERNEL_1, CONFIG_MDIO_INIT_PRIORITY,	\
			      &mdio_pic32mx_driver_api);

DT_INST_FOREACH_STATUS_OKAY(MDIO_PIC32MX_INIT)
