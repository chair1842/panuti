/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <stdio.h>

bool runtarg_temp(target_t* target) {
	target->state = TARGSTATE_DONE;
	printf("%s done :D\n", target->name);
	return true;
}