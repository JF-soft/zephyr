/*
 * Copyright (c) 2026 Jonatan R. Fischer
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr printk -> USB CDC ACM console for PIC32MX795F512L (DM320004, J5),
 * using M-Stack (Apache-2.0) driven by the USB EIC interrupt (vector 45).
 * Requires DEVCFG2 with the USB PLL enabled (0xFFF879D9 on this board).
 */

#include <stdarg.h>

#include <zephyr/arch/exception.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/printk-hooks.h>

#include <pic32mx_regs.h>
#include "usb.h"
#include "usb_ch9.h"
#include "usb_cdc.h"

#define CDC_RING_SIZE 1024
#define CDC_EP        2 /* CDC ACM bulk IN/OUT data endpoint */

#define USB_NODE      DT_NODELABEL(usb)
#define USB_VEC       45

BUILD_ASSERT(DT_IRQN(USB_NODE) == USB_VEC, "USB EIC vector must be 45");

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

/* Used by the fatal error handler where interrupts are locked. Drain the
 * ring and the IN endpoint; usb_service() must be repeated because the
 * endpoint only frees up once the host polls it. The bound keeps a
 * missing host from hanging the fatal path forever.
 */
void pic32mx_usb_cdc_flush_polled(void)
{
	unsigned int retries = 100000U;

	while (retries-- > 0U) {
		usb_service();
		cdc_flush();
		if ((cdc_tail == cdc_head) && !usb_in_endpoint_busy(CDC_EP)) {
			break;
		}
		if (!usb_is_configured() || usb_in_endpoint_halted(CDC_EP)) {
			break;
		}
	}
}

#ifdef CONFIG_EXCEPTION_DUMP_HOOK
static void pic32mx_exception_dump_hook(const char *format, va_list args)
{
	printk_panic();
	vprintk(format, args);
	/* Interrupts are locked on the fatal path; drain the ring and IN
	 * endpoint here so dump lines reach the host without overriding
	 * the weak k_sys_fatal_error_handler() that applications may supply.
	 */
	pic32mx_usb_cdc_flush_polled();
}
#endif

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
	IRQ_CONNECT(DT_IRQN(USB_NODE),
		    DT_IRQ_BY_IDX(USB_NODE, 0, priority),
		    usb_isr, NULL, 0);

	PIC32MX_REG(PIC32MX_IFS1CLR) = PIC32MX_USB_IF;
	usb_init();		/* configures USB and IEC1.USBIE */
	irq_enable(DT_IRQN(USB_NODE));
	__printk_hook_install(pic32mx_cdc_putchar);
#ifdef CONFIG_EXCEPTION_DUMP_HOOK
	arch_exception_set_dump_hook(pic32mx_exception_dump_hook, NULL);
#endif
	return 0;
}

SYS_INIT(pic32mx_cdc_console_init, PRE_KERNEL_2,
	 CONFIG_KERNEL_INIT_PRIORITY_DEVICE);

#ifdef CONFIG_PIC32MX_USB_SOF_JITTER
#include <mips/mipsregs.h>

#define SOF_RING_SIZE 64U /* 64 ms of SOF timestamps */

static uint32_t sof_ring[SOF_RING_SIZE];
static volatile uint32_t sof_head;
static uint32_t sof_tail;

/* Called from usb_service() with USB interrupts serialized. */
void pic32mx_usb_sof_isr(void)
{
	uint32_t head = sof_head;

	sof_ring[head & (SOF_RING_SIZE - 1U)] = read_c0_count();
	sof_head = head + 1U;
}

int pic32mx_usb_sof_next_count(uint32_t *count)
{
	uint32_t head = sof_head;

	if (head - sof_tail > SOF_RING_SIZE) {
		sof_tail = head - SOF_RING_SIZE;
	}
	if (head == sof_tail) {
		return -EAGAIN;
	}
	*count = sof_ring[sof_tail & (SOF_RING_SIZE - 1U)];
	sof_tail++;
	return 0;
}
#endif /* CONFIG_PIC32MX_USB_SOF_JITTER */
