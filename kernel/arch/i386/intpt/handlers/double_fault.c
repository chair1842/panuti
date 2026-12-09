/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "handlers.h"

void double_fault_handler(registers_t* regs) {
	kpanic_frame(regs, "double fault\n");
}