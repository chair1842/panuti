/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef TARGETREG_H
#define TARGETREG_H

#include "pint.h"

bool targetreg_init();
bool targetreg_insert(target_t* target);
target_t* targetreg_find(const char* name);

#endif