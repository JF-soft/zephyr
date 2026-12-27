/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr printk -> USB CDC ACM console for PIC32MX795F512L (DM320004, J5),
 * using M-Stack (Apache-2.0) driven by the USB EIC interrupt (vector 45).
 * Requires DEVCFG2 with the USB PLL enabled (0xFFF879D9 on this board).
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/sys/printk-hooks.h>

#include "usb.h"
#include "usb_ch9.h"
#include "usb_cdc.h"

#define CDC_RING_SIZE 1024
#define CDC_EP        2 /* CDC ACM bulk IN/OUT data endpoint */

#define USB_VEC       45
#define USBIF         BIT(25) /* IFS1<25> / IEC1<25> */
#define IFS1CLR       (*(volatile uint32_t *)0xBF881044)
#define IEC1SET       (*(volatile uint32_t *)0xBF881068)
#define IPC11CLR      (*(volatile uint32_t *)0xBF881144)
#define IPC11SET      (*(volatile uint32_t *)0xBF881148)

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

static void usb_isr(const void *arg)
{
	ARG_UNUSED(arg);

	usb_service();		/* clears the source in U1IR */
	IFS1CLR = USBIF;	/* then clear the peripheral interrupt */
	cdc_flush();		/* chain the next IN packet */
}

/* Used by the fatal error path where interrupts are locked. */
void pic32mx_usb_cdc_flush_polled(void)
{
	usb_service();
	cdc_flush();
}

static int pic32mx_cdc_putchar(int c)
{
	unsigned int key = irq_lock();
	uint16_t next = (cdc_head + 1) % CDC_RING_SIZE;

	if (next != cdc_tail) {
		cdc_ring[cdc_head] = (uint8_t)c;
		cdc_head = next;
	}
	cdc_flush();
	irq_unlock(key);
	return c;
}

static int pic32mx_cdc_console_init(void)
{
	IRQ_CONNECT(USB_VEC, 0, usb_isr, NULL, 0);

	IPC11CLR = 0x1F00;
	IPC11SET = 2 << 10;	/* USBIP = 2 */
	IFS1CLR = USBIF;
	usb_init();		/* enables IEC1.USBIE with USB_USE_INTERRUPTS */
	IEC1SET = USBIF;
	__printk_hook_install(pic32mx_cdc_putchar);
	return 0;
}

SYS_INIT(pic32mx_cdc_console_init, PRE_KERNEL_2,
	 CONFIG_KERNEL_INIT_PRIORITY_DEVICE);
