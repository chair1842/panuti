/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARCH_I386_INTPT_HANDLERS_MAIN_H
#define ARCH_I386_INTPT_HANDLERS_MAIN_H

#include <stdint.h>

typedef struct registers registers_t;
struct registers {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t vector, error;
    uint32_t eip, cs, eflags, useresp, ss;
};

typedef void (*isr_handler_t)(registers_t*);

void register_handler(uint8_t vector, isr_handler_t handler);
void unregister_handler(uint8_t vector, isr_handler_t handler);
void isr_handler(registers_t* regs);

const char* exception_name(uint32_t vector);
int exception_from_user(const registers_t* regs);
void exception_dump(const registers_t* regs);

#endif
