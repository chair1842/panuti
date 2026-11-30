/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/timer.h>
#include "intpt/handlers/main.h"
#include "intpt/handlers/handlers.h"
#include <kernel/klog.h>
#include "drivers/kbd/ps2.h"
#include "drivers/mouse/ps2.h"
#include "kernel/kbd/core.h"
#include <kernel/mouse/core.h>
#include <kernel/serial/core.h>

#define TIMER_FREQ 100

void kearly(void) {
	register_handler(0, dvbz_handler);
	register_handler(6, invalid_opcode_handler);
	register_handler(8, double_fault_handler);
	register_handler(13, gpf_handler);
	register_handler(14, page_fault_handler);
	
	kbd_core_init();

	kbd_ps2_init();

	mouse_core_init();
	mouse_ps2_init();

	serial_register();

	timer_init(TIMER_FREQ);
	klog(KLOG_INFO, "kearly: timer initialized\n");
	__asm__ __volatile__("sti");
}