/*
 * Copyright (c) 2020 Antony Pavlov <antonynpavlov@gmail.com>
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/irq.h>

#include <zephyr/tracing/tracing.h>

#ifdef CONFIG_PIC32MX_USB_CDC_CONSOLE
extern void pic32mx_usb_cdc_poll(void);
extern bool pic32mx_usb_cdc_ready(void);
#endif

static ALWAYS_INLINE void mips_idle(unsigned int key)
{
#if defined(CONFIG_SYS_IDLE_HOOKS)
	sys_trace_idle();
#endif

#ifdef CONFIG_PIC32MX_USB_CDC_CONSOLE
	/* M-Stack runs in polling mode (no USB IRQ). Enumeration needs
	 * < 1.8 ms response, so spin while not configured; once configured,
	 * poll on each idle entry / wake from wait. */
	for (int i = 0; i < 20000; i++) {
		pic32mx_usb_cdc_poll();
		if (pic32mx_usb_cdc_ready() && i > 200) {
			break;
		}
	}
#endif

	/* unlock interrupts */
	irq_unlock(key);

	/* wait for interrupt */
	__asm__ volatile("wait");
}

#ifndef CONFIG_ARCH_HAS_CUSTOM_CPU_IDLE
void arch_cpu_idle(void)
{
	mips_idle(1);
}
#endif

#ifndef CONFIG_ARCH_HAS_CUSTOM_CPU_ATOMIC_IDLE
void arch_cpu_atomic_idle(unsigned int key)
{
	mips_idle(key);
}
#endif
