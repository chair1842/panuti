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

static void status_step(const char* name, bool ok, bool shutdown) {
	uint8_t good = shutdown ? (uint8_t)(ANSI_COLOR_BLACK | (ANSI_COLOR_GREEN << 4)) : (uint8_t)ANSI_COLOR_GREEN;
	uint8_t bad = shutdown ? (uint8_t)(ANSI_COLOR_BLACK | (ANSI_COLOR_RED << 4)) : (uint8_t)ANSI_COLOR_RED;

	set_attr(ok ? good : bad);
	printf("[ %s ]", ok ? "DONE" : "FAIL");
	reset_attr();
	printf(" %s\n", name ? name : "");
}

void pint_step(const char* name, bool ok) {
	status_step(name, ok, false);
}

void pint_target(const char* name, bool ok) {
	status_step(name, ok, false);
}

void pint_shutdown_step(const char* name, bool ok) {
	status_step(name, ok, true);
}

void pint_shutdown_target(const char* name, bool ok) {
	status_step(name, ok, true);
}

void pint_banner(void) {
	set_attr((uint8_t)(ANSI_COLOR_BLACK | (ANSI_COLOR_LIGHT_GREY << 4)));
	printf("\nwelcome to panuti\n\n");
	reset_attr();
}

void pint_clear(void) {
	printf("\f");
}
