/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <panuti/errno.h>
#include <panuti/mmap.h>
#include <stdint.h>

int32_t syshandler_mmapan(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	(void)a4;
	size_t len = a1;
	uint32_t prot = a2;
	uint32_t hint = a3;

	if (prot & ~(uint32_t)(MMAPAN_PROT_READ | MMAPAN_PROT_WRITE | MMAPAN_PROT_EXEC)) {
		return PANUTIERRNO_INVALIDADDR;
	}
	
	if (len == 0 || len > MMAPAN_MAX) {
		return PANUTIERRNO_INVALIDADDR;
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

	return (int32_t)base;
}
