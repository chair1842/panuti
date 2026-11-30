/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/mount.h>

bool runtarg_mount(target_t* target) {
	if (!target->dev || !target->fstype || !target->where) {
		return false;
	}

	target->state = TARGSTATE_RUNNING
	
	int mc = mount(target->where, target->fstype, target->dev);
	if (mc < 0) {
		return false;
	}

	target->state = TARGSTATE_DONE;
	return true;
}