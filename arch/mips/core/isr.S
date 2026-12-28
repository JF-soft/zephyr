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
#ifdef CONFIG_MIPS_PIC32MX_EIC
GTEXT(z_mips_enter_irq_vec)
	.comm z_mips_irq_nested, 4, 4
#endif

SECTION_FUNC(exception.entry, __isr_vec)
	la k0, _mips_interrupt
	jr k0

SECTION_FUNC(exception.other, _mips_interrupt)
#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* PIC32MX-FIX-5: stale comment. soc.c has no EIC dispatcher; all 64
	 * vectors in soc/microchip/pic32mx/vector.S jump to __isr_vec, so
	 * EIC interrupts DO reach _mips_interrupt. The EXL masking here is
	 * real (EIC exceptions do not set EXL), but the "only syscalls and
	 * faults" claim is not. Fix the comment while touching this file. */
	/* Only syscalls and faults reach _mips_interrupt (EIC interrupts go
	 * through pic32mx_eic_dispatch in soc.c, compiled with GCC's
	 * __attribute__((interrupt))). EIC does not set Status.EXL on general
	 * exceptions, so mask interrupts with EXL until eret. */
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

#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* EIC entry masks interrupts via Status.IPL = Cause.RIPL (not EXL),
	 * exactly as GCC's __attribute__((interrupt)) prologue does in the
	 * verified getting-started project. ESF already holds original Status.
	 * Syscalls (below) set EXL because they have no RIPL. */
	srl t2, t1, 10
	ins t0, t2, 10, 6
	ins t0, zero, 1, 4
	mtc0 t0, CP0_STATUS
	ehb
#endif

	/*
	 * Check if exception is the result of an interrupt or not.
	 */
	li k0, CAUSE_EXP_MASK
	and k1, k0, t1
	srl k1, k1, CAUSE_EXP_SHIFT

	/* ExcCode == 8 (SYSCALL) ? */
	li k0, 8
	beq k0, k1, is_kernel_syscall

#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* ExcCode == 0 (INTERRUPT) ? if not, go to unhandled */
	bnez k1, unhandled

	/* EIC: INTSTAT.VEC identifies the pending vector (1:1 with Zephyr IRQ). */
	la t2, 0xbf881010
	lw t2, 0(t2)
	andi a0, t2, 0x3f
	j is_interrupt
#else
	/* a0 = ((cause & status) & CAUSE_IP_MASK) >> CAUSE_IP_SHIFT */
	and t1, t1, t0
	li a0, CAUSE_IP_MASK
	and a0, a0, t1
	srl a0, a0, CAUSE_IP_SHIFT

	/* ExcCode == 0 (INTERRUPT) ? if not, go to unhandled */
	bnez k1, unhandled

	/* cause IP_MASK != 0 ? */
	bnez a0, is_interrupt
#endif

unhandled:
	move a0, sp
	jal z_mips_fault
	eret

is_kernel_syscall:
#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* Syscalls (arch_swap) have no RIPL; set EXL to mask interrupts
	 * during reschedule until eret restores Status. */
	mfc0 k0, CP0_STATUS
	ori k0, k0, 0x2
	mtc0 k0, CP0_STATUS
	ehb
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
	/*
	 * Put 0 into a0: call z_mips_enter_irq() with ipending==0
	 * to prevent spurious interrupt.
	 */
	move a0, zero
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
#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* An EIC IRQ with higher RIPL can preempt an active ISR. Nested
	 * interrupts already run on the IRQ stack and must not reload sp or
	 * reschedule: their ESF sits on top of the outer ISR's frame. */
	/* PIC32MX-FIX-5: this is not a missing increment on the nested path,
	 * but a "chain depth" marker: the outer IRQ increments to 1 and the
	 * nested return below decrements 1 -> 0, falling into
	 * on_thread_stack, which restores the OUTER ESF and erets straight to
	 * the thread, aborting the outer ISR's C handler mid-execution.
	 * Fix: increment for EVERY level, storing before the bnez (branch on
	 * the value read, store the incremented one), so nested returns see
	 * a nonzero counter and take no_reschedule back to the outer handler.
	 * Use t1/t2 for the address/value, never k0/k1: k0/k1 are not saved
	 * in the ESF (DO_CALLER_SAVED above) and a nested IRQ clobbers them.
	 * Also make the read-modify-write atomic (di; ehb before it, restore
	 * Status/IPL afterwards): a higher-RIPL IRQ can preempt between lw
	 * and sw here and see nested == 0, reloading sp from the IRQ stack
	 * and corrupting the outer frame. Verify the disassembly, including
	 * both delay slots. */
	la k0, z_mips_irq_nested
	lw t0, 0(k0)
	bnez t0, nested_interrupt
	addiu t0, t0, 1
	sw t0, 0(k0)
#endif

	/* Save thread stack pointer to temp register k0 */
	move k0, sp

	/* Switch to interrupt stack */
	/* PIC32MX-FIX-5: k1 is expected to still hold _kernel at
	 * on_thread_stack below (OP_LOADREG t2/t3, _kernel_offset_to_*(k1)),
	 * but a nested ISR clobbers k1 in _mips_interrupt (and k1, and
	 * no_reschedule's status restore). Reload _kernel into a saved
	 * register (or into k1 after the C handler returns) as part of the
	 * nesting fix, otherwise the reschedule check reads garbage. */
	la k1, _kernel
	OP_LOADREG sp, _kernel_offset_to_irq_stack(k1)

	/*
	 * Save thread stack pointer on interrupt stack
	 */
	addi sp, sp, -16
	OP_STOREREG k0, 0(sp)

#ifdef CONFIG_MIPS_PIC32MX_EIC
nested_interrupt:
#endif
on_irq_stack:
	/*
	 * Enter C interrupt handling code. Value of ipending will be the
	 * function parameter since we put it in a0
	 */
#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* PIC32MX-FIX-5: di; ehb BEFORE this decrement, otherwise a nested
	 * IRQ taken right after jal returns sees an outdated counter. With
	 * per-level increments, a nested return goes N -> N-1 != 0, so
	 * bnez takes no_reschedule and erets back into the outer C handler;
	 * only the outer level reaches 0 and does on_thread_stack/reschedule.
	 * Use t1/t2 instead of k0 for the counter address. */
	jal z_mips_enter_irq_vec
	la k0, z_mips_irq_nested
	lw t0, 0(k0)
	addiu t0, t0, -1
	sw t0, 0(k0)
	bnez t0, no_reschedule
#else
	jal z_mips_enter_irq
#endif

on_thread_stack:
	/* Restore thread stack pointer */
	OP_LOADREG sp, 0(sp)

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
	mtc0 k0, CP0_EPC
#ifdef CONFIG_MIPS_PIC32MX_EIC
	/* Match GCC's interrupt epilogue: di; ehb before restoring Status. */
	/* PIC32MX-FIX-5: restoring Status from the current ESF before eret
	 * is what returns a nested IRQ to the outer handler at the outer
	 * IPL (Status.IPL = Cause.RIPL on entry). Keep it when adding the
	 * new di; ehb before the counter decrement above. */
	di
	ehb
#endif
	OP_LOADREG k1, ESF_O(status)(sp)
	mtc0 k1, CP0_STATUS
	ehb

	/* Restore caller-saved registers from thread stack */
	LOAD_CALLER_SAVED()

	/* exit ISR */
	eret
