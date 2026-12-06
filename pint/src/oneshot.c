/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/process.h>
#include <stdint.h>

bool runtarg_oneshot(target_t* target) {
	if (!target || !target->exec || *target->exec == '\0') {
		return false;
	}

	target->state = TARGSTATE_RUNNING;

	int in_fd = pint_tty_in();
	int out_fd = pint_tty_out();
	int* in_streams = in_fd >= 0 ? &in_fd : NULL;
	int* out_streams = out_fd >= 0 ? &out_fd : NULL;
	int in_count = in_fd >= 0 ? 1 : 0;
	int out_count = out_fd >= 0 ? 1 : 0;

	pid_t pid = procreate(target->exec, target->argv, (int)target->argc, in_streams, in_count, out_streams, out_count);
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
