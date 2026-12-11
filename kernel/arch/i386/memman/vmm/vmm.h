/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARCH_I386_MEMMAN_VMM_H
#define ARCH_I386_MEMMAN_VMM_H

#include <stdint.h>

typedef struct {
	uint32_t rss_pages;
	uint32_t pt_pages;
	uint32_t vm_pages;
} vmm_usage_t;

#define VMM_FAULT_OK 0
#define VMM_FAULT_BAD (-1)
#define VMM_FAULT_NOMEM (-2)

void vmm_init(void);
int vmm_map(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags);
void vmm_unmap(uint32_t virt_addr);
void vmm_map_in(void* addr_space, uint32_t virt_addr, uint32_t phys_addr, uint32_t flags);
void vmm_map_in_run(void* addr_space, uint32_t virt_addr, const uint32_t* phys, uint32_t count, uint32_t flags);
void vmm_unmap_in(void* addr_space, uint32_t virt_addr);
uint32_t vmm_get_phys(uint32_t virt_addr);
uint32_t vmm_get_pte(uint32_t virt_addr);
void* vmm_create_page_dir(void);
void vmm_destroy_page_dir(void* addr_space);
void* vmm_get_kernel_page_dir(void);
void vmm_get_user_usage(void* addr_space, vmm_usage_t* out);
int vmm_reserve_run(uint32_t virt, uint32_t count, uint32_t flags);
int vmm_reserve_run_in(void* addr_space, uint32_t virt, uint32_t count, uint32_t flags);
int vmm_fault_in(uint32_t virt);
uint32_t vmm_find_free_run(uint32_t hint, uint32_t count);
int vmm_unmap_run_free(uint32_t virt, uint32_t count);

#endif
