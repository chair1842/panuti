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
		case TARGKIND_SERVICE:
			return runtarg_service(target);
		default:
			return true;
	}
}

bool shutdownt_auto(target_t* target) {
	if (!target) {
		return false;
	}

	switch (target->kind) {
		case TARGKIND_MOUNT:
			return shutdownt_mount(target);
		case TARGKIND_SERVICE:
			return shutdownt_service(target);
		default:
			target->state = TARGSTATE_SHUTDOWN;
			return true;
	}
}