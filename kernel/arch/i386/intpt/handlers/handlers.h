/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARCH_I386_INTPT_HANDLERS_H
#define ARCH_I386_INTPT_HANDLERS_H

#include "main.h"
#include <kernel/kpanic.h>
#include <stdio.h>

static inline kpanic_regs_t kpanic_regs_from_frame(const registers_t* regs) {
	kpanic_regs_t r;

	kpanic_capture_segments(&r);
	kpanic_capture_control(&r);

	r.eax = regs->eax;
	r.ebx = regs->ebx;
	r.ecx = regs->ecx;
	r.edx = regs->edx;
	r.esi = regs->esi;
	r.edi = regs->edi;
	r.ebp = regs->ebp;
	r.eip = regs->eip;
	r.eflags = regs->eflags;
	r.cs = regs->cs;
	r.ds = regs->ds;
	r.es = regs->es;
	r.fs = regs->fs;
	r.gs = regs->gs;

	if (regs->cs & 3) {
		r.esp = regs->useresp;
		r.ss = regs->ss;
	} else {
		r.esp = (uint32_t)&regs->useresp;
	}

	r.vector = regs->vector;
	r.error = regs->error;
	r.from_frame = 1;
	return r;
}

#define kpanic_frame(regs, fmt, ...) do { \
	kpanic_regs_t _kpanic_regs = kpanic_regs_from_frame(regs); \
	kpanic_impl(&_kpanic_regs, __FILE__, __LINE__, fmt, ##__VA_ARGS__); \
} while (0)

void page_fault_handler(registers_t* regs);
void gpf_handler(registers_t* regs);
void double_fault_handler(registers_t* regs);
void dvbz_handler(registers_t* regs);
void invalid_opcode_handler(registers_t* regs);

#endif