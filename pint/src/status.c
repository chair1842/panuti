/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "status.h"

#include <kernel/tty.h>
#include <stdint.h>
#include <stdio.h>

static void set_attr(uint8_t attr) {
	printf("\033A%c", (char)attr);
}

static void reset_attr(void) {
	printf("\033R");
}

void pint_step(const char* name, bool ok) {
	set_attr((uint8_t)(ok ? ANSI_COLOR_GREEN : ANSI_COLOR_RED));
	printf("[ %s ]", ok ? "DONE" : "FAIL");
	reset_attr();
	printf(" %s\n", name ? name : "");
}

void pint_target(const char* name, bool ok) {
	pint_step(name, ok);
}

void pint_banner(void) {
	set_attr((uint8_t)(ANSI_COLOR_BLACK | (ANSI_COLOR_LIGHT_GREY << 4)));
	printf("\nwelcome to panuti\n\n");
	reset_attr();
}

void pint_clear(void) {
	printf("\f");
}
