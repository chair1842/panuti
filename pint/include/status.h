/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINT_STATUS_H
#define PINT_STATUS_H

#include <stdbool.h>

void pint_step(const char* name, bool ok);
void pint_target(const char* name, bool ok);
void pint_shutdown_step(const char* name, bool ok);
void pint_shutdown_target(const char* name, bool ok);
void pint_banner(void);
void pint_clear(void);

#endif
