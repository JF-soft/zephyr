/*
 * Copyright (c) 2020 Antony Pavlov <antonynpavlov@gmail.com>
 *
 * based on arch/nios2/core/irq_manage.c
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <kswap.h>
#include <zephyr/logging/log.h>

#ifdef CONFIG_MIPS_EIC
#include <pic32mx_irq.h>
#endif

LOG_MODULE_DECLARE(os, CONFIG_KERNEL_LOG_LEVEL);


uint32_t mips_cp0_status_int_mask;


FUNC_NORETURN void z_irq_spurious(const void *unused)
{
	unsigned long cause;

	ARG_UNUSED(unused);
	cause = (read_c0_cause() & CAUSE_EXP_MASK) >> CAUSE_EXP_SHIFT;

	LOG_ERR("Spurious interrupt detected! CAUSE: %ld", cause);

	z_mips_fatal_error(K_ERR_SPURIOUS_IRQ, NULL);
}

#ifdef CONFIG_MIPS_EIC
/* In EIC mode Status[15:10] is IPL (current priority level), not IM7:IM0.
 * Writing ST0_IP0 << irq there would raise IPL and mask the interrupt
 * instead of enabling it. Interrupt sources are gated by IECx registers
 * and Status.IPL must stay 0 for all priorities to be accepted. The Zephyr
 * IRQ number is the EIC vector number (0..48 on PIC32MX795F512L).
 */
void arch_irq_enable(unsigned int irq)
{
	pic32mx_irq_enable(irq);
}

void arch_irq_disable(unsigned int irq)
{
	pic32mx_irq_disable(irq);
}

int arch_irq_is_enabled(unsigned int irq)
{
	return pic32mx_irq_is_enabled(irq);
}

int z_mips_eic_irq_set_priority(unsigned int irq, unsigned int priority)
{
	return pic32mx_irq_set_priority(irq, priority);
}
#else
void arch_irq_enable(unsigned int irq)
{
	unsigned int key;
	uint32_t irq_mask;

	key = irq_lock();

	irq_mask = ST0_IP0 << irq;
	mips_cp0_status_int_mask |= irq_mask;
	write_c0_status(read_c0_status() | irq_mask);

	irq_unlock(key);
}

void arch_irq_disable(unsigned int irq)
{
	unsigned int key;
	uint32_t irq_mask;

	key = irq_lock();

	irq_mask = ST0_IP0 << irq;
	mips_cp0_status_int_mask &= ~irq_mask;
	write_c0_status(read_c0_status() & ~irq_mask);

	irq_unlock(key);
};

int arch_irq_is_enabled(unsigned int irq)
{
	return read_c0_status() & (ST0_IP0 << irq);
}
#endif

static void mips_isr_dispatch(uint32_t index)
{
#if defined(CONFIG_GEN_SW_ISR_TABLE)
	const struct _isr_table_entry *ite = &_sw_isr_table[index];

	if (IS_ENABLED(CONFIG_TRACING_ISR)) {
		sys_trace_isr_enter();
	}

	ite->isr(ite->arg);

	if (IS_ENABLED(CONFIG_TRACING_ISR)) {
		sys_trace_isr_exit();
	}
#else
	ARG_UNUSED(index);
	z_irq_spurious(NULL);
#endif
}

void z_mips_enter_irq(uint32_t ipending)
{
	_current_cpu->nested++;

#ifdef CONFIG_IRQ_OFFLOAD
	z_irq_do_offload();
#endif

	while (ipending) {
		int index = find_lsb_set(ipending) - 1;

		ipending &= ~BIT(index);
		mips_isr_dispatch(index);
	}

	_current_cpu->nested--;

	if (IS_ENABLED(CONFIG_STACK_SENTINEL)) {
		z_check_stack_sentinel();
	}
}

#ifdef CONFIG_MIPS_EIC
void z_mips_enter_irq_vec(uint32_t vec)
{
	_current_cpu->nested++;

#ifdef CONFIG_IRQ_OFFLOAD
	/* A syscall entering for irq_offload has no EIC vector (-1).
	 * arch_irq_offload() locks interrupts before installing the routine
	 * and clears it before running it, so a hardware IRQ never sees a
	 * pending offload: only this path calls z_irq_do_offload().
	 */
	if (vec == UINT32_MAX) {
		z_irq_do_offload();
		_current_cpu->nested--;
		return;
	}
#endif

	if (vec < CONFIG_NUM_IRQS) {
		mips_isr_dispatch(vec);
	} else {
		z_irq_spurious(NULL);
	}

	_current_cpu->nested--;

	if (IS_ENABLED(CONFIG_STACK_SENTINEL)) {
		z_check_stack_sentinel();
	}
}
#endif /* CONFIG_MIPS_EIC */

#ifdef CONFIG_DYNAMIC_INTERRUPTS
int arch_irq_connect_dynamic(unsigned int irq, unsigned int priority,
			     void (*routine)(const void *parameter),
			     const void *parameter, uint32_t flags)
{
#ifdef CONFIG_MIPS_EIC
	int ret = z_mips_eic_irq_set_priority(irq, priority);

	if (ret != 0) {
		return ret;
	}
#else
	ARG_UNUSED(priority);
#endif
	ARG_UNUSED(flags);

	z_isr_install(irq, routine, parameter);
	return irq;
}
#endif /* CONFIG_DYNAMIC_INTERRUPTS */
