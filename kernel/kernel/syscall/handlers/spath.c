/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <panuti/errno.h>
#include <kernel/syscall/handlers.h>
#include <kernel/mem/usr.h>
#include "path_common.h"

int32_t syshandler_spath(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	int streamno = (int)a1;
	bool is_out = a2 != 0;
	char* buf = (char*)a3;
	size_t len = (size_t)a4;

	if (!kernel_usrptr_verify(buf, len) || len == 0) {
		return PANUTIERRNO_INVALIDADDR;
	}

	task_t* t = sched_current();
	if (!t) {
		return PANUTIERRNO_PLAINERR;
	}

	handle_t* h = nullptr;
	if (is_out) {
		if (streamno < 0 || streamno >= t->no_out_streams) {
			return PANUTIERRNO_INVALIDARG;
		}
		
		h = &t->out_streams[streamno];
	} else {
		if (streamno < 0 || streamno >= t->no_in_streams) {
			return PANUTIERRNO_INVALIDARG;
		}
		
		h = &t->in_streams[streamno];
	}

	return build_inode_path(h->inode, buf, len);
}
