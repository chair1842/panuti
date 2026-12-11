/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/mmap.h>
#include <panuti/syscall/syscallsf.h>

int32_t mmapf(size_t len, int prot, void* addr_hint, mmap_fd_t* mmap_fd) {
	return panutisysf_mmapf(len, prot, addr_hint, mmap_fd);
}
