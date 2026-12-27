/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr printk -> USB CDC ACM console for PIC32MX795F512L (DM320004, J5),
 * using M-Stack (Apache-2.0) in polling mode from the Zephyr idle thread.
 * Requires DEVCFG2 with the USB PLL enabled (0xFFF879D9 on this board).
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/sys/printk-hooks.h>

#include "usb.h"
#include "usb_ch9.h"
#include "usb_cdc.h"

#define CDC_RING_SIZE 256
#define CDC_EP        2 /* CDC ACM bulk IN/OUT data endpoint */

static uint8_t cdc_ring[CDC_RING_SIZE];
static uint16_t cdc_head;
static uint16_t cdc_tail;

static struct cdc_line_coding cdc_line_coding = {
	.dwDTERate = 115200,
	.bCharFormat = 1, /* 1 stop bit */
	.bParityType = 0, /* none */
	.bDataBits = 8,
};

int8_t pic32mx_cdc_set_line_coding(uint8_t interface,
				   const struct cdc_line_coding *coding)
{
	ARG_UNUSED(interface);
	cdc_line_coding = *coding;
	return 0;
}

int8_t pic32mx_cdc_get_line_coding(uint8_t interface,
				   struct cdc_line_coding *coding)
{
	ARG_UNUSED(interface);
	*coding = cdc_line_coding;
	return 0;
}

int8_t pic32mx_cdc_set_control_line_state(uint8_t interface, bool dtr, bool rts)
{
	ARG_UNUSED(interface);
	ARG_UNUSED(dtr);
	ARG_UNUSED(rts);
	return 0;
}

int8_t pic32mx_cdc_send_break(uint8_t interface, uint16_t duration)
{
	ARG_UNUSED(interface);
	ARG_UNUSED(duration);
	return 0;
}

int8_t pic32mx_cdc_setup_request(const struct setup_packet *setup)
{
	return process_cdc_setup_request(setup);
}

bool pic32mx_usb_cdc_ready(void)
{
	return usb_is_configured();
}

static void cdc_flush(void)
{
	unsigned char *buf;
	unsigned n = 0;

	if (!usb_is_configured() || usb_in_endpoint_halted(CDC_EP) ||
	    usb_in_endpoint_busy(CDC_EP)) {
		return;
	}

	buf = usb_get_in_buffer(CDC_EP);
	while (cdc_tail != cdc_head && n < EP_2_IN_LEN) {
		buf[n++] = cdc_ring[cdc_tail];
		cdc_tail = (cdc_tail + 1) % CDC_RING_SIZE;
	}

	if (n > 0) {
		usb_send_in_buffer(CDC_EP, n);
	}
}

void pic32mx_usb_cdc_poll(void)
{
	usb_service();
	cdc_flush();
}

static int pic32mx_cdc_putchar(int c)
{
	uint16_t next = (cdc_head + 1) % CDC_RING_SIZE;

	if (next != cdc_tail) {
		cdc_ring[cdc_head] = (uint8_t)c;
		cdc_head = next;
	}
	return c;
}

static int pic32mx_cdc_console_init(void)
{
	usb_init();
	__printk_hook_install(pic32mx_cdc_putchar);
	return 0;
}

SYS_INIT(pic32mx_cdc_console_init, PRE_KERNEL_2,
	 CONFIG_KERNEL_INIT_PRIORITY_DEVICE);
