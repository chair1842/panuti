/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/process.h>
#include <stdint.h>

bool runtarg_service(target_t* target) {
	if (!target || !target->exec || *target->exec == '\0') {
		return false;
	}

	target->state = TARGSTATE_RUNNING;

	pid_t pid = procreate(target->exec, target->argv, (int)target->argc, NULL, 0, NULL, 0);
	if ((int32_t)pid < 0) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	target->pid = pid;

	int ec = 0;
	int rc = wait(pid, &ec);
	target->pid = 0;

	if (rc != 0 || ec != 0) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	target->state = TARGSTATE_DONE;
	return true;
}
