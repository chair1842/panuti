/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "main.h"
#include "../pic/pic.h"
#include <kernel/klog.h>

#define ISR_MAX_HANDLERS 8

typedef struct {
	isr_handler_t handlers[ISR_MAX_HANDLERS];
	uint8_t count;
} isr_handler_list_t;

static isr_handler_list_t isr_handlers[256];

void register_handler(uint8_t vector, isr_handler_t handler) {
	isr_handler_list_t* list = &isr_handlers[vector];

	if (!handler) {
		return;
	}

	for (uint8_t i = 0; i < list->count; i++) {
		if (list->handlers[i] == handler) {
			return;
		}
	}

	if (list->count >= ISR_MAX_HANDLERS) {
		klog(KLOG_WARN, "interrupt: vector %u handler table full\n", vector);
		return;
	}

	list->handlers[list->count++] = handler;
}

void unregister_handler(uint8_t vector, isr_handler_t handler) {
	isr_handler_list_t* list = &isr_handlers[vector];

	for (uint8_t i = 0; i < list->count; i++) {
		if (list->handlers[i] != handler) {
			continue;
		}

		for (uint8_t j = i + 1; j < list->count; j++) {
			list->handlers[j - 1] = list->handlers[j];
		}

		list->count--;
		return;
	}
}

void isr_handler(registers_t* regs) {
	isr_handler_list_t* list = &isr_handlers[regs->vector];
	isr_handler_t handlers[ISR_MAX_HANDLERS];
	uint8_t count = list->count;

	for (uint8_t i = 0; i < count; i++) {
		handlers[i] = list->handlers[i];
	}

	if (regs->vector >= 32 && regs->vector < 48) {
		pic_send_eoi(regs->vector - 32);
	}

	for (uint8_t i = 0; i < count; i++) {
		handlers[i](regs);
	}

	if (count == 0 && regs->vector < 32) {
		klog(KLOG_WARN, "interrupt not handled: %d\n", regs->vector);
	}
}
