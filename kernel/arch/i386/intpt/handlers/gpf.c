/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "handlers.h"

void gpf_handler(registers_t* regs) {
	if (regs->error & 0x1) {
		uint8_t table = (regs->error >> 1) & 0x3;
		uint16_t index = (regs->error >> 3) & 0x1fff;
		const char* table_name[] = { "GDT", "IDT", "LDT", "IDT" };
		kpanic_frame(
			regs,
			"general protection fault\n  error=0x%04x (selector: %s[%d])\n",
			regs->error, table_name[table], index
		);
	}

	kpanic_frame(regs, "general protection fault\n  error=0x%04x\n", regs->error);
}
