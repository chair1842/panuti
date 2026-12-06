/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "status.h"

#include <stdint.h>
#include "runners.h"

#define COLOR_BLACK 0
#define COLOR_GREEN 2
#define COLOR_RED 4
#define COLOR_LIGHT_BROWN 14
#define COLOR_LIGHT_GREY 7

static void set_attr(uint8_t attr) {
	pint_printf("\033A%c", (char)attr);
}

static void reset_attr(void) {
	pint_printf("\033R");
}

static void status_step(const char* name, bool ok) {
	uint8_t good = (uint8_t)COLOR_GREEN;
	uint8_t bad = (uint8_t)COLOR_RED;

	set_attr(ok ? good : bad);
	pint_printf("[ %s ]", ok ? "DONE" : "FAIL");
	reset_attr();
	pint_printf(" %s\n", name ? name : "");
}

void pint_step(const char* name, bool ok) {
	status_step(name, ok);
}

void pint_target(const char* name, bool ok) {
	status_step(name, ok);
}

void pint_shutdown_step(const char* name, bool ok) {
	status_step(name, ok);
}

void pint_shutdown_target(const char* name, bool ok) {
	status_step(name, ok);
}

void pint_banner(void) {
	set_attr((uint8_t)(COLOR_BLACK | (COLOR_LIGHT_GREY << 4)));
	pint_printf("\nwelcome to panuti\n\n");
	reset_attr();
}

void pint_clear(void) {
	pint_printf("\f");
}
