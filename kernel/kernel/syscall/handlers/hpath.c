/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <panuti/errno.h>
#include <kernel/syscall/handlers.h>
#include <kernel/mem/usr.h>
#include "path_common.h"

int32_t syshandler_hpath(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	(void)a4;
	int fd = (int)a1;
	char* buf = (char*)a2;
	size_t len = (size_t)a3;

	if (!kernel_usrptr_verify(buf, len) || len == 0) {
		return PANUTIERRNO_INVALIDADDR;
	}

	task_t* t = sched_current();
	if (!t) {
		return PANUTIERRNO_PLAINERR;
	}

	handle_t* h = task_return_hslot((uint32_t)fd, t);
	if (!h) {
		return PANUTIERRNO_BADFD;
	}

	return build_inode_path(h->inode, buf, len);
}
