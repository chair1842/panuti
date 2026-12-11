/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/memman/memman.h>
#include "pmm/pmm.h"
#include "vmm/vmm.h"

int memman_map(uint32_t virt, uint32_t phys, uint32_t flags) {
	return vmm_map(virt, phys, flags);
}

void memman_unmap(uint32_t virt) {
	vmm_unmap(virt);
}

void memman_map_in(addr_space_t addr_space, uint32_t virt, uint32_t phys, uint32_t flags) {
	vmm_map_in(addr_space, virt, phys, flags);
}

void memman_map_in_run(addr_space_t addr_space, uint32_t virt, const uint32_t* phys, uint32_t count, uint32_t flags) {
	vmm_map_in_run(addr_space, virt, phys, count, flags);
}

void memman_unmap_in(addr_space_t addr_space, uint32_t virt) {
	vmm_unmap_in(addr_space, virt);
}

uint32_t memman_get_phys(uint32_t virt) {
	return vmm_get_phys(virt);
}

uint32_t memman_get_pte(uint32_t virt) {
	return vmm_get_pte(virt);
}

uint32_t memman_alloc_frame(void) {
	return pmm_allocp();
}

void memman_free_frame(uint32_t phys) {
	pmm_freep(phys);
}

uint32_t memman_total_frames(void) {
	return pmm_total_frames();
}

uint32_t memman_free_frames(void) {
	return pmm_free_frames();
}

uint32_t memman_double_frees(void) {
	return pmm_double_frees();
}

uint32_t memman_rejects(void) {
	return pmm_rejects();
}

void* memman_get_kernel_addr_space(void) {
	return vmm_get_kernel_page_dir();
}

void memman_get_addr_space_usage(addr_space_t addr_space, memman_usage_t* out) {
	vmm_usage_t usage;

	if (!out) {
		return;
	}

	vmm_get_user_usage(addr_space, &usage);
	out->rss_pages = usage.rss_pages;
	out->pt_pages = usage.pt_pages;
	out->vm_pages = usage.vm_pages;
}

void* memman_create_addr_space(void) {
	return vmm_create_page_dir();
}

void memman_destroy_addr_space(addr_space_t addr_space) {
	vmm_destroy_page_dir(addr_space);
}

int memman_reserve_run(uint32_t virt, uint32_t count, uint32_t flags) {
	return vmm_reserve_run(virt, count, flags);
}

int memman_reserve_run_in(addr_space_t addr_space, uint32_t virt, uint32_t count, uint32_t flags) {
	return vmm_reserve_run_in(addr_space, virt, count, flags);
}

int memman_fault_in(uint32_t virt) {
	return vmm_fault_in(virt);
}

uint32_t memman_find_free_run(uint32_t hint, uint32_t count) {
	return vmm_find_free_run(hint, count);
}

int memman_unmap_run_free(uint32_t virt, uint32_t count) {
	return vmm_unmap_run_free(virt, count);
}
