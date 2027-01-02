/*
 * Copyright (c) 2027 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * PIC32MX USB OTG full-speed device controller (DS60001156K §11).
 * Fase 1 skeleton: device registration and build integration; endpoint
 * handling and interrupt processing are implemented in the next phase.
 */

#include "udc_common.h"

#include <errno.h>

#include <zephyr/drivers/usb/udc.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <pic32mx_regs.h>

LOG_MODULE_REGISTER(udc_pic32mx, CONFIG_UDC_DRIVER_LOG_LEVEL);

#define DT_DRV_COMPAT microchip_pic32mx_usbfs

struct udc_pic32mx_config {
	uint32_t num_bidir_endpoints;
};

static enum udc_bus_speed udc_pic32mx_device_speed(const struct device *dev)
{
	ARG_UNUSED(dev);
	return UDC_BUS_SPEED_FS;
}

static int udc_pic32mx_init(const struct device *dev)
{
	const struct udc_pic32mx_config *cfg = dev->config;
	struct udc_data *data = dev->data;

	/* DEVCFG2.UPLLEN must be set, otherwise the USB PLL is silent. */
	if ((PIC32MX_REG(PIC32MX_DEVCFG2) & PIC32MX_DEVCFG2_UPLLEN) != 0U) {
		LOG_ERR("DEVCFG2.UPLLEN is disabled; USB will not enumerate");
		return -ENODEV;
	}

	for (size_t i = 0U; i < cfg->num_bidir_endpoints; i++) {
		data->ep_lut[i] = NULL;
	}
	data->caps.hs = 0U;
	data->caps.mps0 = UDC_MPS0_64;

	LOG_INF("PIC32MX USB FS controller initialized (%u endpoints)",
		cfg->num_bidir_endpoints);
	return 0;
}

static int udc_pic32mx_enable(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOSYS;
}

static int udc_pic32mx_disable(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOSYS;
}

static int udc_pic32mx_shutdown(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOSYS;
}

static int udc_pic32mx_set_address(const struct device *dev, const uint8_t addr)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(addr);
	return -ENOSYS;
}

static int udc_pic32mx_host_wakeup(const struct device *dev)
{
	ARG_UNUSED(dev);
	return -ENOSYS;
}

static int udc_pic32mx_ep_enable(const struct device *dev,
				 struct udc_ep_config *const cfg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	return -ENOSYS;
}

static int udc_pic32mx_ep_disable(const struct device *dev,
				  struct udc_ep_config *const cfg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	return -ENOSYS;
}

static int udc_pic32mx_ep_set_halt(const struct device *dev,
				   struct udc_ep_config *const cfg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	return -ENOSYS;
}

static int udc_pic32mx_ep_clear_halt(const struct device *dev,
				     struct udc_ep_config *const cfg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	return -ENOSYS;
}

static int udc_pic32mx_ep_enqueue(const struct device *dev,
				  struct udc_ep_config *const cfg,
				  struct net_buf *const buf)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	ARG_UNUSED(buf);
	return -ENOSYS;
}

static int udc_pic32mx_ep_dequeue(const struct device *dev,
				  struct udc_ep_config *const cfg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cfg);
	return -ENOSYS;
}

static void udc_pic32mx_lock(const struct device *dev)
{
	(void)udc_lock_internal(dev, K_FOREVER);
}

static void udc_pic32mx_unlock(const struct device *dev)
{
	(void)udc_unlock_internal(dev);
}

static const struct udc_api udc_pic32mx_api = {
	.device_speed = udc_pic32mx_device_speed,
	.init = udc_pic32mx_init,
	.enable = udc_pic32mx_enable,
	.disable = udc_pic32mx_disable,
	.shutdown = udc_pic32mx_shutdown,
	.set_address = udc_pic32mx_set_address,
	.host_wakeup = udc_pic32mx_host_wakeup,
	.ep_enable = udc_pic32mx_ep_enable,
	.ep_disable = udc_pic32mx_ep_disable,
	.ep_set_halt = udc_pic32mx_ep_set_halt,
	.ep_clear_halt = udc_pic32mx_ep_clear_halt,
	.ep_enqueue = udc_pic32mx_ep_enqueue,
	.ep_dequeue = udc_pic32mx_ep_dequeue,
	.lock = udc_pic32mx_lock,
	.unlock = udc_pic32mx_unlock,
};

#define UDC_PIC32MX_INIT(inst) \
	static const struct udc_pic32mx_config udc_pic32mx_cfg_##inst = { \
		.num_bidir_endpoints = DT_INST_PROP(inst, num_bidir_endpoints),\
	}; \
	static struct udc_data udc_data_##inst = { \
		.mutex = Z_MUTEX_INITIALIZER(udc_data_##inst.mutex), \
	}; \
	DEVICE_DT_INST_DEFINE(inst, NULL, NULL,				\
			      &udc_data_##inst, &udc_pic32mx_cfg_##inst, \
			      POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE,\
			      &udc_pic32mx_api);

DT_INST_FOREACH_STATUS_OKAY(UDC_PIC32MX_INIT)
