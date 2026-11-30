/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"

bool runtarg_auto(target_t* target) {
	if (!target) {
		return false;
	}
	
	switch (target->kind) {
		case TARGKIND_MOUNT:
			return runtarg_mount(target);
		case TARGKIND_ONESHOT:
			return runtarg_oneshot(target);
		default:
			return runtarg_temp(target);
	}
}