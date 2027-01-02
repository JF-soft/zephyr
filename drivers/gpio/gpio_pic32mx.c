/*
 * Copyright (c) 2026-2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX GPIO driver (DS60001156K §12, DS61120D §12.4). Interrupts and
 * internal pull-ups are provided by the shared Change Notice (CN) module,
 * whose pin mapping for the 100-pin MX795 is taken from DS60001156K.
 */

#define DT_DRV_COMPAT microchip_pic32mx_gpio

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/irq.h>
#include <zephyr/sys/util.h>

#include <pic32mx_regs.h>

/* PIC32MX I/O port register offsets: TRISx +0x00, PORTx +0x10, LATx +0x20 */
#define PIC32MX_TRIS_OFFSET 0x00
#define PIC32MX_PORT_OFFSET 0x10
#define PIC32MX_LAT_OFFSET  0x20
#define PIC32MX_PORT_STRIDE 0x40U

#define CN_NODE DT_NODELABEL(cn)

struct gpio_pic32mx_data {
	struct gpio_driver_data common;
	sys_slist_t callbacks;
};

struct gpio_pic32mx_config {
	uint32_t base;
	uint32_t ngpios;
	uint8_t port;
};

/* CN bit for each pin of PORTA..PORTG on the 100-pin MX795, or -1 when the
 * pin has no Change Notice capability (DS60001156K pin descriptions).
 */
static const int8_t pic32mx_cn_map[7][16] = {
	/* PORTA */ {-1, -1, -1, -1, -1, -1, -1, -1,
		    -1, -1, -1, -1, -1, -1, -1, -1},
	/* PORTB */ {-1, -1, -1,  5,  6,  7, -1, -1,
		    -1, -1, -1, -1, -1, -1, -1, 12},
	/* PORTC */ {-1, -1, -1, -1, -1, -1, -1, -1,
		    -1, -1, -1, -1, -1,  1,  0, -1},
	/* PORTD */ {-1, -1, -1, -1, 13, 14, 15, 16,
		    -1, -1, -1, -1, -1, 19, 20, 21},
	/* PORTE */ {-1, -1, -1, -1, -1, -1, -1, -1,
		    -1, -1, -1, -1, -1, -1, -1, -1},
	/* PORTF */ {-1, -1, -1, -1, 17, 18, -1, -1,
		    -1, -1, -1, -1, -1, -1, -1, -1},
	/* PORTG */ {-1, -1, -1, -1, -1, -1,  8,  9,
		    10, 11, -1, -1, -1, -1, -1, -1},
};

#define GPIO_PORT_DEVICE(letter)					\
	COND_CODE_1(DT_NODE_HAS_STATUS(DT_NODELABEL(gpio##letter), okay), \
		    (DEVICE_DT_GET(DT_NODELABEL(gpio##letter))), (NULL))

static const struct device *const pic32mx_gpio_ports[7] = {
	GPIO_PORT_DEVICE(a), GPIO_PORT_DEVICE(b), GPIO_PORT_DEVICE(c),
	GPIO_PORT_DEVICE(d), GPIO_PORT_DEVICE(e), GPIO_PORT_DEVICE(f),
	GPIO_PORT_DEVICE(g),
};

static uint32_t pic32mx_reg(const struct device *dev, uint32_t offset)
{
	const struct gpio_pic32mx_config *cfg = dev->config;

	return cfg->base + offset;
}

static int8_t pic32mx_cn_bit(const struct device *dev, gpio_pin_t pin)
{
	const struct gpio_pic32mx_config *cfg = dev->config;

	if (cfg->port >= ARRAY_SIZE(pic32mx_cn_map) || pin >= 16U) {
		return -1;
	}
	return pic32mx_cn_map[cfg->port][pin];
}

static void gpio_pic32mx_cn_isr(const void *arg)
{
	ARG_UNUSED(arg);

	PIC32MX_REG(PIC32MX_IFS1CLR) = CNIF;

	for (size_t port = 0; port < ARRAY_SIZE(pic32mx_gpio_ports); port++) {
		const struct device *dev = pic32mx_gpio_ports[port];
		struct gpio_pic32mx_data *data;
		uint32_t pins = 0;
		uint32_t cnen = PIC32MX_REG(PIC32MX_CNEN);

		if (dev == NULL || !device_is_ready(dev)) {
			continue;
		}
		data = dev->data;
		for (gpio_pin_t pin = 0; pin < 16U; pin++) {
			int8_t cn = pic32mx_cn_map[port][pin];

			if (cn >= 0 && (cnen & BIT(cn)) != 0U) {
				pins |= BIT(pin);
			}
		}
		if (pins != 0U) {
			gpio_fire_callbacks(&data->callbacks, dev, pins);
		}
	}
}

static int gpio_pic32mx_init_cn(void)
{
	IRQ_CONNECT(DT_IRQN(CN_NODE), DT_IRQ_BY_IDX(CN_NODE, 0, priority),
		    gpio_pic32mx_cn_isr, NULL, 0);
	return 0;
}

SYS_INIT(gpio_pic32mx_init_cn, POST_KERNEL, CONFIG_GPIO_INIT_PRIORITY);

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
	int8_t cn = pic32mx_cn_bit(dev, pin);

	if ((flags & GPIO_INPUT) == 0 && (flags & GPIO_OUTPUT) == 0) {
		return -ENOTSUP;
	}
	if ((flags & GPIO_OUTPUT) != 0) {
		if ((flags & GPIO_OUTPUT_INIT_HIGH) != 0) {
			PIC32MX_REG(lat) |= mask;
		} else if ((flags & GPIO_OUTPUT_INIT_LOW) != 0) {
			PIC32MX_REG(lat) &= ~mask;
		}
		PIC32MX_REG(tris) &= ~mask;
	} else {
		PIC32MX_REG(tris) |= mask;
	}

	if ((flags & GPIO_PULL_UP) != 0) {
		if (cn < 0) {
			return -ENOTSUP;
		}
		PIC32MX_REG(PIC32MX_CNPUESET) = BIT(cn);
	}
	if ((flags & GPIO_PULL_DOWN) != 0) {
		return -ENOTSUP;
	}
	return 0;
}

static int gpio_pic32mx_pin_interrupt_configure(const struct device *dev,
					gpio_pin_t pin, enum gpio_int_mode mode,
					enum gpio_int_trig trig)
{
	const struct gpio_pic32mx_config *cfg = dev->config;
	int8_t cn;

	if (pin >= cfg->ngpios) {
		return -EINVAL;
	}
	cn = pic32mx_cn_bit(dev, pin);
	if (cn < 0) {
		return -ENOTSUP;
	}

	if (mode == GPIO_INT_MODE_DISABLED) {
		PIC32MX_REG(PIC32MX_CNENCLR) = BIT(cn);
		return 0;
	}
	/* CN detects level changes on both edges; direction/level interrupts
	 * require INT0..4 and are not implemented here.
	 */
	if (mode != GPIO_INT_MODE_EDGE || trig != GPIO_INT_TRIG_BOTH) {
		return -ENOTSUP;
	}

	PIC32MX_REG(PIC32MX_CNCONSET) = CNCON_ON;
	PIC32MX_REG(PIC32MX_IFS1CLR) = CNIF;
	PIC32MX_REG(PIC32MX_CNENSET) = BIT(cn);
	irq_enable(DT_IRQN(CN_NODE));
	return 0;
}

static int gpio_pic32mx_manage_callback(const struct device *dev,
					struct gpio_callback *cb, bool set)
{
	struct gpio_pic32mx_data *data = dev->data;

	return gpio_manage_callback(&data->callbacks, cb, set);
}

static int gpio_pic32mx_port_get_raw(const struct device *dev, uint32_t *value)
{
	*value = PIC32MX_REG(pic32mx_reg(dev, PIC32MX_PORT_OFFSET)) & 0xffff;
	return 0;
}

static int gpio_pic32mx_port_set_masked_raw(const struct device *dev,
					    uint32_t mask, uint32_t value)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);
	uint32_t cur = PIC32MX_REG(lat);

	PIC32MX_REG(lat) = (cur & ~mask) | (value & mask);
	return 0;
}

static int gpio_pic32mx_port_set_bits_raw(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	PIC32MX_REG(lat) |= mask;
	return 0;
}

static int gpio_pic32mx_port_clear_bits_raw(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	PIC32MX_REG(lat) &= ~mask;
	return 0;
}

static int gpio_pic32mx_port_toggle_bits(const struct device *dev, uint32_t mask)
{
	uint32_t lat = pic32mx_reg(dev, PIC32MX_LAT_OFFSET);

	PIC32MX_REG(lat) ^= mask;
	return 0;
}

static const struct gpio_driver_api gpio_pic32mx_api = {
	.pin_configure = gpio_pic32mx_pin_configure,
	.pin_interrupt_configure = gpio_pic32mx_pin_interrupt_configure,
	.manage_callback = gpio_pic32mx_manage_callback,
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
			.port = (DT_INST_REG_ADDR(inst) - 0xBF886000U) / \
				PIC32MX_PORT_STRIDE,			\
		};							\
									\
	static struct gpio_pic32mx_data gpio_pic32mx_data_##inst;	\
	DEVICE_DT_INST_DEFINE(inst, gpio_pic32mx_init, NULL,		\
			      &gpio_pic32mx_data_##inst,		\
			      &gpio_pic32mx_cfg_##inst, POST_KERNEL,	\
			      CONFIG_GPIO_INIT_PRIORITY, &gpio_pic32mx_api);

DT_INST_FOREACH_STATUS_OKAY(GPIO_PIC32MX_INIT)
