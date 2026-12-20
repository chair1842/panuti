/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINT_RUNNERS_H
#define PINT_RUNNERS_H

#include "pint.h"

// detects the shithole kind and then delegates the running to a shithole runner
bool runtarg_auto(target_t* target);

bool runtarg_mount(target_t* target);
bool runtarg_oneshot(target_t* target);
bool runtarg_service(target_t* target);

bool shutdownt_auto(target_t* target);

bool shutdownt_mount(target_t* target);
bool shutdownt_service(target_t* target);

void service_supervise(void);
bool service_restart(target_t* target);
bool service_stop(target_t* target);

bool pint_tty_init(void);
int pint_tty_in(void);
int pint_tty_out(void);
int pint_printf(const char* fmt, ...);

#endif