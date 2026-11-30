/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/mount.h>
#include <panuti/registry.h>
#include <stdlib.h>

static target_t** mounted_targets;
static size_t mounted_count;
static size_t mounted_cap;

static bool track_mount(target_t* target) {
	if (mounted_count == mounted_cap) {
		size_t next_cap = mounted_cap ? mounted_cap * 2 : 8;
		target_t** grown = realloc(mounted_targets, next_cap * sizeof(*grown));
		if (!grown) {
			return false;
		}

		mounted_targets = grown;
		mounted_cap = next_cap;
	}

	mounted_targets[mounted_count++] = target;
	return true;
}

bool runtarg_mount(target_t* target) {
	if (!target || !target->dev || !target->fstype || !target->where) {
		return false;
	}

	target->state = TARGSTATE_RUNNING;
	
	mkdir(target->where);

	if (mount(target->where, target->fstype, target->dev) != 0) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	if (!track_mount(target)) {
		unmount(target->where);
		target->state = TARGSTATE_FAILED;
		return false;
	}

	target->state = TARGSTATE_DONE;
	return true;
}
