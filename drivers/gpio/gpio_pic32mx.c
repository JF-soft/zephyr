/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT microchip_pic32mx_gpio

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/sys/util.h>

/* PIC32MX I/O port register offsets: TRISx +0x00, PORTx +0x10, LATx +0x20 */
#define PIC32MX_TRIS_OFFSET 0x00
#define PIC32MX_PORT_OFFSET 0x10
#define PIC32MX_LAT_OFFSET  0x20

struct gpio_pic32mx_data {
	struct gpio_driver_data common;
};

struct gpio_pic32mx_config {
	uint32_t base;
	uint32_t ngpios;
};

static uint32_t pic32mx_reg(const struct device *dev, uint32_t offset)
{
	const struct gpio_pic32mx_config *cfg = dev->config;

	return cfg->base + offset;
}

static int gpio_pic32mx_pin_configure(const struct device *dev, gpio_pin_t pin,
				      gpio_flags_t flags)
{
	const struct gpio_pic32mx_config *cfg = dev->config;

	if (pin >= cfg->ngpios) {
		return -EINVAL;
	}

	uint32_t tris = pic32mx_reg(dev, PIC32MX_TRIS_OFFSET);
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);
	uint32_t mask = BIT(pin);

	if ((flags & GPIO_INPUT) == 0 && (flags & GPIO_OUTPUT) == 0) {
		return -ENOTSUP;
	}
	if ((flags & GPIO_OUTPUT) != 0) {
		if ((flags & GPIO_OUTPUT_INIT_HIGH) != 0) {
			sys_write32(sys_read32(lat) | mask, lat);
		} else if ((flags & GPIO_OUTPUT_INIT_LOW) != 0) {
			sys_write32(sys_read32(lat) & ~mask, lat);
		}
		sys_write32(sys_read32(tris) & ~mask, tris);
	} else {
		sys_write32(sys_read32(tris) | mask, tris);
	}
	if ((flags & GPIO_PULL_UP) != 0 || (flags & GPIO_PULL_DOWN) != 0) {
		return -ENOTSUP;
	}
	return 0;
}

static int gpio_pic32mx_port_get_raw(const struct device *dev, uint32_t *value)
{
	*value = sys_read32(pic32mx_reg(dev, PIC32MX_PORT_OFFSET)) & 0xffff;
	return 0;
}

static int gpio_pic32mx_port_set_masked_raw(const struct device *dev,
					    uint32_t mask, uint32_t value)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);
	uint32_t cur = sys_read32(lat);

	sys_write32((cur & ~mask) | (value & mask), lat);
	return 0;
}

static int gpio_pic32mx_port_set_bits_raw(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	sys_write32(sys_read32(lat) | mask, lat);
	return 0;
}

static int gpio_pic32mx_port_clear_bits_raw(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	sys_write32(sys_read32(lat) & ~mask, lat);
	return 0;
}

static int gpio_pic32mx_port_toggle_bits(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	sys_write32(sys_read32(lat) ^ mask, lat);
	return 0;
}

static const struct gpio_driver_api gpio_pic32mx_api = {
	.pin_configure = gpio_pic32mx_pin_configure,
	.port_get_raw = gpio_pic32mx_port_get_raw,
	.port_set_masked_raw = gpio_pic32mx_port_set_masked_raw,
	.port_set_bits_raw = gpio_pic32mx_port_set_bits_raw,
	.port_clear_bits_raw = gpio_pic32mx_port_clear_bits_raw,
	.port_toggle_bits = gpio_pic32mx_port_toggle_bits,
};

static int gpio_pic32mx_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

#define GPIO_PIC32MX_INIT(inst)						\
	static const struct gpio_pic32mx_config				\
		gpio_pic32mx_cfg_##inst = {				\
			.base = DT_INST_REG_ADDR(inst),			\
			.ngpios = MIN(DT_INST_PROP(inst, ngpios), 16U),	\
		};							\
									\
	static struct gpio_pic32mx_data gpio_pic32mx_data_##inst;	\
	DEVICE_DT_INST_DEFINE(inst, gpio_pic32mx_init, NULL,		\
			      &gpio_pic32mx_data_##inst,		\
			      &gpio_pic32mx_cfg_##inst, POST_KERNEL,	\
			      CONFIG_GPIO_INIT_PRIORITY, &gpio_pic32mx_api);

DT_INST_FOREACH_STATUS_OKAY(GPIO_PIC32MX_INIT)
