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

#endif