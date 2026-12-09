/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_KPANIC_H
#define _KERNEL_KPANIC_H

#include <stdint.h>

typedef struct kpanic_regs {
	uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
	uint32_t cs, ds, es, fs, gs, ss;
	uint32_t cr0, cr2, cr3;

	uint32_t vector, error;
	uint8_t from_frame;
} kpanic_regs_t;

static inline __attribute__((always_inline)) void kpanic_capture_control(kpanic_regs_t* r) {
	uint32_t v;

	__asm__ volatile("mov %%cr0, %0" : "=r"(v));
	r->cr0 = v;
	__asm__ volatile("mov %%cr2, %0" : "=r"(v));
	r->cr2 = v;
	__asm__ volatile("mov %%cr3, %0" : "=r"(v));
	r->cr3 = v;
}

static inline __attribute__((always_inline)) void kpanic_capture_segments(kpanic_regs_t* r) {
	uint32_t v;

	__asm__ volatile("mov %%cs, %0" : "=r"(v));
	r->cs = v;
	__asm__ volatile("mov %%ds, %0" : "=r"(v));
	r->ds = v;
	__asm__ volatile("mov %%es, %0" : "=r"(v));
	r->es = v;
	__asm__ volatile("mov %%fs, %0" : "=r"(v));
	r->fs = v;
	__asm__ volatile("mov %%gs, %0" : "=r"(v));
	r->gs = v;
	__asm__ volatile("mov %%ss, %0" : "=r"(v));
	r->ss = v;
}

static inline __attribute__((always_inline)) void kpanic_capture(kpanic_regs_t* r) {
	uint32_t v;

	__asm__ volatile("movl %%eax, %0" : "=m"(r->eax));
	__asm__ volatile("movl %%ebx, %0" : "=m"(r->ebx));
	__asm__ volatile("movl %%ecx, %0" : "=m"(r->ecx));
	__asm__ volatile("movl %%edx, %0" : "=m"(r->edx));
	__asm__ volatile("movl %%esi, %0" : "=m"(r->esi));
	__asm__ volatile("movl %%edi, %0" : "=m"(r->edi));
	__asm__ volatile("movl %%ebp, %0" : "=m"(r->ebp));
	__asm__ volatile("movl %%esp, %0" : "=m"(r->esp));

	__asm__ volatile("call 1f\n1:\tpopl %0" : "=r"(v));
	r->eip = v;
	__asm__ volatile("pushfl\n\tpopl %0" : "=r"(v));
	r->eflags = v;

	kpanic_capture_segments(r);
	kpanic_capture_control(r);

	r->vector = 0;
	r->error = 0;
	r->from_frame = 0;
}

#define kpanic(fmt, ...) do { \
	kpanic_regs_t _kpanic_regs; \
	kpanic_capture(&_kpanic_regs); \
	kpanic_impl(&_kpanic_regs, __FILE__, __LINE__, fmt, ##__VA_ARGS__); \
} while (0)

__attribute__((noreturn)) void kpanic_impl(const kpanic_regs_t* regs, const char *file, int line, const char *fmt, ...);

#endif
