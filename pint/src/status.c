/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "status.h"

#include "runners.h"

#define ANSI_RESET "\033[0m"
#define ANSI_GREEN "\033[32m"
#define ANSI_RED "\033[31m"
#define ANSI_BANNER "\033[30;47m"
#define ANSI_CLEAR "\033[0m\033[2J\033[H"

static void status_step(const char* name, bool ok) {
	pint_printf(ok ? ANSI_GREEN : ANSI_RED);
	pint_printf("[ %s ]", ok ? "DONE" : "FAIL");
	pint_printf(ANSI_RESET);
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
	pint_printf(ANSI_BANNER "\nwelcome to panuti\n\n" ANSI_RESET);
}

void pint_clear(void) {
	pint_printf(ANSI_CLEAR);
}
