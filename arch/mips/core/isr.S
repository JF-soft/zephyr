/*
 * Copyright (c) 2021 Antony Pavlov <antonynpavlov@gmail.com>
 *
 * based on arch/riscv/core/isr.S and arch/nios2/core/exception.S
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/toolchain.h>
#include <zephyr/kernel_structs.h>
#include <offsets_short.h>
#include <zephyr/arch/cpu.h>

#include <mips/regdef.h>
#include <mips/mipsregs.h>

#ifdef CONFIG_MIPS_EIC
#include <soc_isr.h>
#endif

#define ESF_O(FIELD)	__struct_arch_esf_##FIELD##_OFFSET
#define THREAD_O(FIELD)	_thread_offset_to_##FIELD

/* Convenience macros for loading/storing register states. */

#define DO_CALLEE_SAVED(op, reg) \
	op s0, THREAD_O(s0)(reg)		;\
	op s1, THREAD_O(s1)(reg)		;\
	op s2, THREAD_O(s2)(reg)		;\
	op s3, THREAD_O(s3)(reg)		;\
	op s4, THREAD_O(s4)(reg)		;\
	op s5, THREAD_O(s5)(reg)		;\
	op s6, THREAD_O(s6)(reg)		;\
	op s7, THREAD_O(s7)(reg)		;\
	op s8, THREAD_O(s8)(reg)		;

#define STORE_CALLEE_SAVED(reg) \
	DO_CALLEE_SAVED(OP_STOREREG, reg)

#define LOAD_CALLEE_SAVED(reg) \
	DO_CALLEE_SAVED(OP_LOADREG, reg)

#define DO_CALLER_SAVED(op) \
	op ra, ESF_O(ra)(sp)		;\
	op gp, ESF_O(gp)(sp)		;\
	op AT, ESF_O(at)(sp)		;\
	op t0, ESF_O(t0)(sp)		;\
	op t1, ESF_O(t1)(sp)		;\
	op t2, ESF_O(t2)(sp)		;\
	op t3, ESF_O(t3)(sp)		;\
	op t4, ESF_O(t4)(sp)		;\
	op t5, ESF_O(t5)(sp)		;\
	op t6, ESF_O(t6)(sp)		;\
	op t7, ESF_O(t7)(sp)		;\
	op t8, ESF_O(t8)(sp)		;\
	op t9, ESF_O(t9)(sp)		;\
	op a0, ESF_O(a0)(sp)		;\
	op a1, ESF_O(a1)(sp)		;\
	op a2, ESF_O(a2)(sp)		;\
	op a3, ESF_O(a3)(sp)		;\
	op v0, ESF_O(v0)(sp)		;\
	op v1, ESF_O(v1)(sp)		;

#define STORE_CALLER_SAVED() \
	addi sp, sp, -__struct_arch_esf_SIZEOF	;\
	DO_CALLER_SAVED(OP_STOREREG)		;

#define LOAD_CALLER_SAVED() \
	DO_CALLER_SAVED(OP_LOADREG)		;\
	addi sp, sp, __struct_arch_esf_SIZEOF	;

/* imports */
GTEXT(z_mips_fault)

GTEXT(_errno_neg_eagain)
GTEXT(z_thread_mark_switched_in)
GTEXT(z_thread_mark_switched_out)

/* exports */
GTEXT(__isr_vec)
#ifdef CONFIG_MIPS_EIC
GTEXT(z_mips_enter_irq_vec)
	.comm z_mips_irq_nested, 4, 4
#endif

SECTION_FUNC(exception.entry, __isr_vec)
	la k0, _mips_interrupt
	jr k0

SECTION_FUNC(exception.other, _mips_interrupt)
#ifdef CONFIG_MIPS_EIC
	/* EXL masks interrupts until IPL = RIPL is set and sp is on the
	 * IRQ stack. M4K sets EXL on exception entry (M4K SUM rev 02.03,
	 * 4.6 "General Exception Processing"); clearing KSU/ERL/EXL
	 * re-enables nesting, as in the EIC nested handler of 4.3.1.3. */
	mfc0 k0, CP0_STATUS
	ori k0, k0, 0x2
	mtc0 k0, CP0_STATUS
	ehb
#endif
	.set noat
	/*
	 * Save caller-saved registers on current thread stack.
	 */
	STORE_CALLER_SAVED()

	/* save CP0 registers */
	mfhi t0
	mflo t1
	OP_STOREREG t0, ESF_O(hi)(sp)
	OP_STOREREG t1, ESF_O(lo)(sp)
	mfc0 t0, CP0_EPC
	OP_STOREREG t0, ESF_O(epc)(sp)
	mfc0 t1, CP0_BADVADDR
	OP_STOREREG t1, ESF_O(badvaddr)(sp)
	mfc0 t0, CP0_STATUS
	OP_STOREREG t0, ESF_O(status)(sp)
	mfc0 t1, CP0_CAUSE
	OP_STOREREG t1, ESF_O(cause)(sp)

#ifdef CONFIG_MIPS_EIC
	/* Prepare Status with IPL = Cause.RIPL for EIC, but keep EXL set
	 * (masking all interrupts) until sp is on the IRQ stack and
	 * z_mips_irq_nested has been incremented in is_interrupt. Otherwise a
	 * higher-priority EIC IRQ could preempt here while sp still points at
	 * the thread stack and enter as a non-nested interrupt, clobbering the
	 * outer ESF. EXL is cleared only on the interrupt path below (DS60001108H
	 * 8.3/8.7.1); syscalls and irq_offload keep EXL set. ESF already holds
	 * the original Status.
	 */
	srl t2, t1, 10
	ins t0, t2, 10, 6
	move t4, t0
#endif

	/*
	 * Check if exception is the result of an interrupt or not.
	 */
	/* Use caller-saved registers here: k0/k1 are not preserved across
	 * nested EIC interrupts (they are not saved in the ESF). */
	li t2, CAUSE_EXP_MASK
	and t3, t2, t1
	srl t3, t3, CAUSE_EXP_SHIFT

	/* ExcCode == 8 (SYSCALL) ? */
	li t2, 8
	beq t2, t3, is_kernel_syscall

#ifdef CONFIG_MIPS_EIC
	/* ExcCode == 0 (INTERRUPT) ? if not, go to unhandled */
	bnez t3, unhandled

	/* EIC: INTSTAT.VEC identifies the pending vector (1:1 with Zephyr IRQ).
	 * Clear EXL, ERL and UM for the interrupt path only, so nested IRQs are
	 * possible once Status is written at nested_interrupt. Syscalls take
	 * is_kernel_syscall above and keep EXL set for irq_offload/reschedule.
	 */
	SOC_IRQ_VECTOR a0, t2
	ins t4, zero, 1, 4
	j is_interrupt
#else
	/* a0 = ((cause & status) & CAUSE_IP_MASK) >> CAUSE_IP_SHIFT */
	and t1, t1, t0
	li a0, CAUSE_IP_MASK
	and a0, a0, t1
	srl a0, a0, CAUSE_IP_SHIFT

	/* ExcCode == 0 (INTERRUPT) ? if not, go to unhandled */
	bnez t3, unhandled

	/* cause IP_MASK != 0 ? */
	bnez a0, is_interrupt
#endif

unhandled:
	move a0, sp
	jal z_mips_fault
	eret

is_kernel_syscall:
#ifdef CONFIG_MIPS_EIC
	/* Syscalls (arch_swap) have no RIPL; set EXL to mask interrupts
	 * during reschedule until eret restores Status. irq_offload jumps to
	 * is_interrupt below, so keep EXL set in t4 for that path as well. */
	mfc0 k0, CP0_STATUS
	ori k0, k0, 0x2
	mtc0 k0, CP0_STATUS
	ehb
	move t4, k0		/* irq_offload runs with EXL=1 */
#endif
	/*
	 * A syscall is the result of an syscall instruction, in which case the
	 * EPC will contain the address of the syscall instruction.
	 * Increment saved EPC by 4 to prevent triggering the same syscall
	 * again upon exiting the ISR.
	 */
	OP_LOADREG k0, ESF_O(epc)(sp)
	addi k0, k0, 4
	OP_STOREREG k0, ESF_O(epc)(sp)

#ifdef CONFIG_IRQ_OFFLOAD
	/*
	 * Determine if the system call is the result of an IRQ offloading.
	 * Done by checking if _offload_routine is not pointing to NULL.
	 * If NULL, jump to reschedule to perform a context-switch, otherwise,
	 * jump to is_interrupt to handle the IRQ offload.
	 */
	la t0, _offload_routine
	OP_LOADREG t1, 0(t0)
#ifdef CONFIG_MIPS_EIC
	/* No EIC vector for a syscall: pass -1 so z_mips_enter_irq_vec()
	 * runs the offload routine without dispatching a spurious vector. */
	li a0, -1
#else
	/* Put 0 into a0: call z_mips_enter_irq() with ipending==0
	 * to prevent spurious interrupt. */
	move a0, zero
#endif
	bnez t1, is_interrupt
#endif /* CONFIG_IRQ_OFFLOAD */

	/*
	 * Go to reschedule to handle context-switch
	 */
	j reschedule

is_interrupt:
	/*
	 * Save current thread stack pointer and switch
	 * stack pointer to interrupt stack.
	 */
#ifdef CONFIG_MIPS_EIC
	/* An EIC IRQ with higher RIPL can preempt an active ISR. Nested
	 * interrupts already run on the IRQ stack and must not reload sp or
	 * reschedule: their ESF sits on top of the outer ISR's frame.
	 * EXL is still set from the prologue: no EIC IRQ can preempt while
	 * the nesting count and the IRQ stack pointer are being updated.
	 * Use caller-saved registers: k0/k1 are not saved in the ESF. */
	la t1, z_mips_irq_nested
	lw t0, 0(t1)
	addiu t2, t0, 1
	sw t2, 0(t1)
	bnez t0, nested_interrupt
	nop
#endif

	/* Save thread stack pointer to temp register t1 */
	move t1, sp

	/* Switch to interrupt stack */
	la t2, _kernel
	OP_LOADREG sp, _kernel_offset_to_irq_stack(t2)

	/*
	 * Save thread stack pointer on interrupt stack
	 */
	addi sp, sp, -16
	OP_STOREREG t1, 0(sp)

#ifdef CONFIG_MIPS_EIC
nested_interrupt:
	/* Now sp is on the IRQ stack and z_mips_irq_nested is up to date.
	 * t4 has IPL = Cause.RIPL and EXL/ERL/UM cleared on the interrupt
	 * path (or EXL set for irq_offload), so only strictly higher-priority
	 * EIC IRQs can preempt an ISR.
	 */
	mtc0 t4, CP0_STATUS
	ehb
#endif
on_irq_stack:
	/*
	 * Enter C interrupt handling code. Value of ipending will be the
	 * function parameter since we put it in a0
	 */
#ifdef CONFIG_MIPS_EIC
	jal z_mips_enter_irq_vec
	/* Mask interrupts before decrementing so a nested IRQ cannot slip
	 * in between jal and the counter update. no_reschedule restores
	 * Status from the current ESF before eret. */
	di
	ehb
	la t1, z_mips_irq_nested
	lw t0, 0(t1)
	addiu t0, t0, -1
	sw t0, 0(t1)
	bnez t0, no_reschedule
	nop
#else
	jal z_mips_enter_irq
#endif

on_thread_stack:
	/* Restore thread stack pointer */
	OP_LOADREG sp, 0(sp)

	/* Reload _kernel: a nested ISR may have clobbered k1. */
	la k1, _kernel

#ifdef CONFIG_PREEMPT_ENABLED
	/*
	 * Check if we need to perform a reschedule
	 */

	/* Get pointer to _kernel.current */
	OP_LOADREG t2, _kernel_offset_to_current(k1)

	/*
	 * Check if next thread to schedule is current thread.
	 * If yes do not perform a reschedule
	 */
	OP_LOADREG t3, _kernel_offset_to_ready_q_cache(k1)
	beq t3, t2, no_reschedule
#else
	j no_reschedule
#endif /* CONFIG_PREEMPT_ENABLED */

reschedule:
#ifdef CONFIG_INSTRUMENT_THREAD_SWITCHING
	jal z_thread_mark_switched_out
#endif
	/*
	 * Check if the current thread is the same as the thread on the ready Q. If
	 * so, do not reschedule.
	 * Note:
	 *   Sometimes this code is execute back-to-back before the target thread
	 *   has a chance to run. If this happens, the current thread and the
	 *   target thread will be the same.
	 */
	la t0, _kernel
	OP_LOADREG t2, _kernel_offset_to_current(t0)
	OP_LOADREG t3, _kernel_offset_to_ready_q_cache(t0)
	beq t2, t3, no_reschedule

	/* Get reference to _kernel */
	la t0, _kernel

	/* Get pointer to _kernel.current */
	OP_LOADREG t1, _kernel_offset_to_current(t0)

	/*
	 * Save callee-saved registers of current kernel thread
	 * prior to handle context-switching
	 */
	STORE_CALLEE_SAVED(t1)

skip_callee_saved_reg:

	/*
	 * Save stack pointer of current thread and set the default return value
	 * of z_swap to _errno_neg_eagain for the thread.
	 */
	OP_STOREREG sp, _thread_offset_to_sp(t1)
	la t2, _errno_neg_eagain
	lw t3, 0(t2)
	sw t3, _thread_offset_to_swap_return_value(t1)

	/* Get next thread to schedule. */
	OP_LOADREG t1, _kernel_offset_to_ready_q_cache(t0)

	/*
	 * Set _kernel.current to new thread loaded in t1
	 */
	OP_STOREREG t1, _kernel_offset_to_current(t0)

	/* Switch to new thread stack */
	OP_LOADREG sp, _thread_offset_to_sp(t1)

	/* Restore callee-saved registers of new thread */
	LOAD_CALLEE_SAVED(t1)

#ifdef CONFIG_INSTRUMENT_THREAD_SWITCHING
	jal z_thread_mark_switched_in
#endif

	/* fallthrough */

no_reschedule:
	/* restore CP0 */
	OP_LOADREG t1, ESF_O(hi)(sp)
	OP_LOADREG t2, ESF_O(lo)(sp)
	mthi t1
	mtlo t2

	OP_LOADREG k0, ESF_O(epc)(sp)
#ifdef CONFIG_MIPS_EIC
	/* Keep IE clear while restoring EPC and GPRs: an EIC IRQ taken after
	 * EPC is written and before eret would overwrite CP0_EPC, making the
	 * outer eret jump to the wrong address. */
	di
	ehb
#endif
	mtc0 k0, CP0_EPC
	OP_LOADREG k1, ESF_O(status)(sp)

	/* Restore caller-saved registers from thread stack */
	LOAD_CALLER_SAVED()

	/* Restore Status immediately before eret, as GCC's interrupt epilogue
	 * does, so no interrupt can be taken with the outer EPC live. */
	mtc0 k1, CP0_STATUS
	eret
