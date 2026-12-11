/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/mem/usr.h>
#include <panuti/errno.h>
#include <stddef.h>
#include <stdint.h>
#include <kernel/memman/filemap.h>
#include <kernel/sched/sched.h>

int32_t syshandler_munmap(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	(void)a3;
	(void)a4;
	uint32_t addr = a1;
	size_t len = a2;

	if (len == 0) {
		return PANUTIERRNO_INVALIDADDR;
	}

	if (addr & PAGE_MASK) {
		return PANUTIERRNO_INVALIDADDR;
	}

	if (!kernel_is_user_range((void*)addr, len)) {
		return PANUTIERRNO_INVALIDADDR;
	}

	uint32_t npages = ((uint32_t)len + PAGE_MASK) / PAGE_SIZE;
	filemap_unmap(sched_current(), addr, npages);
	memman_unmap_run_free(addr, npages);

	return PANUTIERRNO_PLAINSUCCESS;
}
