/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/fs.h>
#include <kernel/handle/handle.h>
#include <kernel/mem/usr.h>
#include <kernel/memman/filemap.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/syscall/handlers.h>
#include <panuti/errno.h>
#include <panuti/mmap.h>
#include <stdint.h>

int32_t syshandler_mmapf(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	size_t len = a1;
	uint32_t prot = a2;
	uint32_t hint = a3;
	const mmap_fd_t* user_args = (const mmap_fd_t*)a4;

	if (!kernel_usrptr_verify(user_args, sizeof(mmap_fd_t))) {
		return PANUTIERRNO_INVALIDADDR;
	}

	mmap_fd_t args = *user_args;

	if (prot & ~(uint32_t)(MMAPAN_PROT_READ | MMAPAN_PROT_WRITE | MMAPAN_PROT_EXEC)) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (len == 0 || len > MMAPAN_MAX) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (args.flag != MMAPF_SHARED && args.flag != MMAPF_PRIVATE) {
		return PANUTIERRNO_INVALIDARG;
	}

	if ((args.offset & PAGE_MASK) || args.offset > UINT32_MAX - MMAPAN_MAX) {
		return PANUTIERRNO_INVALIDARG;
	}

	task_t* t = sched_current();
	handle_t* h = task_return_hslot((uint32_t)args.fd, t);
	if (!h) {
		return PANUTIERRNO_BADFD;
	}

	if (h->ops != &fs_file_ops) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	uint32_t npages = ((uint32_t)len + PAGE_MASK) / PAGE_SIZE;
	uint32_t base = memman_find_free_run(hint, npages);
	if (base == 0) {
		return PANUTIERRNO_NOMEM;
	}

	uint32_t flags = MEMMAN_PRESENT;
	if (prot & (MMAPAN_PROT_READ | MMAPAN_PROT_WRITE)) {
		flags |= MEMMAN_USER;
	}

	if (prot & MMAPAN_PROT_WRITE) {
		flags |= MEMMAN_RW;
	}

	if (memman_reserve_run(base, npages, flags) != 0) {
		return PANUTIERRNO_NOMEM;
	}

	int rc;
	if (args.flag == MMAPF_SHARED) {
		rc = filemap_map_shared(t, h->impl, base, npages, (uint32_t)args.offset, flags);
	} else {
		rc = filemap_map_private(h->impl, base, npages, (uint32_t)args.offset, flags);
	}

	if (rc != 0) {
		memman_unmap_run_free(base, npages);
		return rc;
	}

	return (int32_t)base;
}
