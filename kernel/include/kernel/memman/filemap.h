/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_MEMMAN_FILEMAP_H
#define _KERNEL_MEMMAN_FILEMAP_H

#include <stddef.h>
#include <stdint.h>

struct task;

int filemap_map_private(void* file, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags);
int filemap_map_shared(struct task* t, void* file, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags);
int filemap_map_device(struct task* t, const void* kbuf, uint32_t base, uint32_t npages, uint32_t flags, void (*release)(void* impl), void* impl);
void filemap_unmap(struct task* t, uint32_t addr, uint32_t npages);
void filemap_release_all(struct task* t);

#endif
