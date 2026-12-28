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

#include <pic32mx_regs.h>
#include "usb.h"
#include "usb_ch9.h"
#include "usb_cdc.h"

#define CDC_RING_SIZE 1024
#define CDC_EP        2 /* CDC ACM bulk IN/OUT data endpoint */

#define USB_VEC       45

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
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_USB_IF;
	cdc_flush();		/* chain the next IN packet */
}

/* PIC32MX-FIX-6: replace this single-pass helper with a bounded flush
 * loop used AFTER the fatal dump: repeat usb_service() + cdc_flush()
 * until cdc_tail == cdc_head and !usb_in_endpoint_busy(CDC_EP), with a
 * timeout (loop count or CP0 Count) so a missing host or halted endpoint
 * cannot hang forever; bail early on !usb_is_configured(). usb_service()
 * must be repeated because the IN endpoint only becomes free when the
 * host polls it. cdc_flush sends at most EP_2_IN_LEN = 64 bytes per
 * packet, while the ring is 1024 bytes and the dump is longer than one
 * packet. See fatal.c (PIC32MX-FIX-6) for where to hook it.
 */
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

	PIC32MX_REG(PIC32MX_IPC11CLR) = PIC32MX_USB_IP_MASK;
	PIC32MX_REG(PIC32MX_IPC11SET) = 2U << PIC32MX_USB_IP_SHIFT;
	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_USB_IF;
	usb_init();		/* enables IEC1.USBIE with USB_USE_INTERRUPTS */
	PIC32MX_REG(PIC32MX_IEC1SET) = PIC32MX_USB_IF;
	/* PIC32MX-FIX-6: acceptance caveat for the baseline build
	 * (samples/net/dhcpv4_client has CONFIG_LOG=y and this board has
	 * CONFIG_UART_CONSOLE=n): EXCEPTION_DUMP uses LOG_ERR, deferred mode
	 * by default, and LOG_BACKEND_UART depends on UART_CONSOLE, so no
	 * log backend is active and the dump never reaches this printk hook.
	 * Flushing this ring alone cannot make "the complete dump reaches
	 * the host" pass; route exception output through printk (dump hook /
	 * CONFIG_EXCEPTION_DUMP_HOOK) or supply an active logging backend
	 * before testing k_panic().
	 */
	__printk_hook_install(pic32mx_cdc_putchar);
	return 0;
}

SYS_INIT(pic32mx_cdc_console_init, PRE_KERNEL_2,
	 CONFIG_KERNEL_INIT_PRIORITY_DEVICE);
