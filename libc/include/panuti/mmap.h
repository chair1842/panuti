/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_MMAP_H
#define _PANUTI_MMAP_H

#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

#define MMAPAN_PROT_NONE 0x0
#define MMAPAN_PROT_READ 0x1
#define MMAPAN_PROT_WRITE 0x2
#define MMAPAN_PROT_EXEC 0x4

#define MMAPAN_MAX (16 * 1024 * 1024)

typedef enum mmapf_flag {
	MMAPF_SHARED,
	MMAPF_PRIVATE
} mmapf_flag_t;

typedef struct mmap_fd {
	mmapf_flag_t flag;
	int fd;
	uint64_t offset; // must be page aligned
} mmap_fd_t;

int32_t mmapan(size_t len, int prot, void* addr_hint);
int32_t mmapf(size_t len, int prot, void* addr_hint, mmap_fd_t* mmap_fd);
int32_t munmap(void* addr, size_t len);

#if defined(__cplusplus)
}
#endif

#endif
