/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/kpanic.h>
#include <kernel/kpanic_fb.h>
#include <kernel/cpu.h>
#include <kernel/fbcon/fbcon.h>
#include <stdarg.h>
#include <stdio.h>

#define PANIC_BG 0xAA0000
#define PANIC_FG 0xFFFFFF
#define PANIC_TITLE 0xFFFF55
#define PANIC_WHERE 0xFFAA00
#define PANIC_REGS 0x55FFFF

#define FG_COLOR_PANIC ANSI_COLOR_LIGHT_RED
#define BG_COLOR_PANIC ANSI_COLOR_BROWN

static void panic_regs(int (*pf)(const char*, ...), const kpanic_regs_t* r) {
	pf("EAX %08x  EBX %08x  ECX %08x\n", r->eax, r->ebx, r->ecx);
	pf("EDX %08x  ESI %08x  EDI %08x\n", r->edx, r->esi, r->edi);
	pf("EBP %08x  ESP %08x  EIP %08x\n", r->ebp, r->esp, r->eip);
	pf("EFL %08x  CR0 %08x  CR2 %08x\n", r->eflags, r->cr0, r->cr2);
	pf("CR3 %08x  CS %04x  DS %04x  ES %04x\n", r->cr3, r->cs, r->ds, r->es);
	pf("FS %04x  GS %04x  SS %04x\n", r->fs, r->gs, r->ss);

	if (r->from_frame) {
		pf("VEC %02x  ERR %08x\n", r->vector, r->error);
	}
}

void kpanic_impl(const kpanic_regs_t* regs, const char *file, int line, const char *fmt, ...) {
	__asm__ volatile("cli");

	va_list args;
	va_start(args, fmt);

	if (kpanic_fb_begin(PANIC_FG, PANIC_BG) == 0) {
		kpanic_fb_color(PANIC_TITLE, PANIC_BG);
		kpanic_fb_printf("AWW SHUCKS :P\n");
		kpanic_fb_printf("THE PANUTI KERNEL PANICKED\n");
		kpanic_fb_printf("RESTART YOUR SYSTEM\n\n");

		kpanic_fb_color(PANIC_WHERE, PANIC_BG);
		kpanic_fb_printf("%s:%d\n", file, line);

		kpanic_fb_color(PANIC_FG, PANIC_BG);
		kpanic_fb_vprintf(fmt, args);
		kpanic_fb_nl();
		kpanic_fb_printf("\n");

		kpanic_fb_color(PANIC_REGS, PANIC_BG);
		panic_regs(kpanic_fb_printf, regs);
	}

	va_end(args);

	cpu_halt();
}
