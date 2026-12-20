/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/process.h>
#include <stdint.h>
#include <panuti/errno.h>

#define ONESHOT_TIMEOUT_CS 6000

bool runtarg_oneshot(target_t* target) {
	if (!target || !target->exec || *target->exec == '\0') {
		pint_printf("pint: oneshot '%s' has no exec\n", target && target->name ? target->name : "?");
		if (target) {
			target->state = TARGSTATE_FAILED;
		}
		
		return false;
	}

	target->state = TARGSTATE_RUNNING;

	int in_fd = pint_tty_in();
	int out_fd = pint_tty_out();
	int* in_streams = in_fd >= 0 ? &in_fd : NULL;
	int* out_streams = out_fd >= 0 ? &out_fd : NULL;
	int in_count = in_fd >= 0 ? 1 : 0;
	int out_count = out_fd >= 0 ? 1 : 0;

	pid_t pid = procreate(
		target->exec,
		target->argv,
		(int)target->argc,
		in_streams, in_count,
		out_streams, out_count
	);
	
	if ((int32_t)pid < 0) {
		pint_printf("pint: failed to start oneshot '%s'\n", target->name ? target->name : "?");
		target->state = TARGSTATE_FAILED;
		return false;
	}

	target->pid = pid;

	int ec = 0;
	uint32_t waited = 0;
	while (1) {
		int rc = waitp(pid, &ec);
		if (rc == PANUTIERRNO_PLAINSUCCESS) {
			target->pid = 0;
			if (ec != 0) {
				pint_printf("pint: oneshot '%s' failed (ec=%d)\n", target->name ? target->name : "?", ec);
				target->state = TARGSTATE_FAILED;
				return false;
			}

			target->state = TARGSTATE_DONE;
			return true;
		}

		if (rc != PANUTIERRNO_BUSY) {
			pint_printf("pint: oneshot '%s' wait failed\n", target->name ? target->name : "?");
			target->pid = 0;
			target->state = TARGSTATE_FAILED;
			return false;
		}

		if (waited >= ONESHOT_TIMEOUT_CS) {
			pint_printf("pint: oneshot '%s' timed out, killing\n", target->name ? target->name : "?");
			kill(pid);
			wait(pid, &ec);
			target->pid = 0;
			target->state = TARGSTATE_FAILED;
			return false;
		}

		sleep(10);
		waited += 10;
	}
}
