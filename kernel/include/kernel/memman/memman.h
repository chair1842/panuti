/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_MEMMAN_H
#define _KERNEL_MEMMAN_H

#include <stdint.h>

#define MEMMAN_PRESENT 0x1
#define MEMMAN_RW 0x2
#define MEMMAN_USER 0x4
#define MEMMAN_CACHE_DISABLE 0x10

typedef void* addr_space_t;

typedef struct {
	uint32_t rss_pages;
	uint32_t pt_pages;
} memman_usage_t;

int memman_map(uint32_t virt, uint32_t phys, uint32_t flags);
void memman_unmap(uint32_t virt);
void memman_map_in(addr_space_t addr_space, uint32_t virt, uint32_t phys, uint32_t flags);

// map `count` consecutive virtual pages from `virt` onto phys[0..count) with a
// single cr3 switch, instead of the two flushes per page memman_map_in costs
void memman_map_in_run(addr_space_t addr_space, uint32_t virt, const uint32_t* phys, uint32_t count, uint32_t flags);
void memman_unmap_in(addr_space_t addr_space, uint32_t virt);
uint32_t memman_get_phys(uint32_t virt);
uint32_t memman_alloc_frame(void);
void memman_free_frame(uint32_t phys);

// Physical frame accounting. total is the post-init managed baseline, so
// total - free is the number of frames allocated since boot.
uint32_t memman_total_frames(void);
uint32_t memman_free_frames(void);
uint32_t memman_double_frees(void);
uint32_t memman_rejects(void);

addr_space_t memman_create_addr_space(void);
/* Frees every user frame, page table, and the page directory of an address space. */
void memman_destroy_addr_space(addr_space_t addr_space);
addr_space_t memman_get_kernel_addr_space(void);
void memman_get_addr_space_usage(addr_space_t addr_space, memman_usage_t* out);

// Anonymous page mapping primitives for the userspace allocator. See the
// matching comments in vmm.h for the contracts.
int memman_map_zeroed_run(uint32_t virt, const uint32_t* phys, uint32_t count, uint32_t flags);
uint32_t memman_find_free_run(uint32_t hint, uint32_t count);
int memman_unmap_run_free(uint32_t virt, uint32_t count);

#endif
