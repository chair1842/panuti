/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "vmm.h"
#include "../pmm/pmm.h"
#include <string.h>
#include <kernel/klog.h>
#include <kernel/irq.h>
#include <kernel/mem/usr.h>
#include <kernel/memman/layout.h>

#define RECURSIVE_TABLE_BASE 0xFFC00000

#define KERNEL_PDE_START (KERNEL_VIRT_OFFSET >> 22)
#define RECURSIVE_PDE_INDEX 1023
#define PAGE_DIR_ENTRIES 1024

#define PAGE_PRESENT 0x1
#define PAGE_RW 0x2
#define PAGE_USER 0x4
#define PAGE_LAZY 0x200
#define PAGE_SHARED 0x400

extern uint32_t boot_page_dir[1024];
extern uint32_t boot_page_table[1024];

static uint32_t* pte_get_table(uint32_t pde_i) {
	return (uint32_t*)(RECURSIVE_TABLE_BASE + pde_i * 0x1000);
}

static uint32_t* current_page_dir(void) {
	return (uint32_t*)(RECURSIVE_TABLE_BASE + RECURSIVE_PDE_INDEX * PAGE_SIZE);
}

static uint32_t read_cr3(void) {
	uint32_t value;
	__asm__ __volatile__("mov %%cr3, %0" : "=r"(value));
	return value;
}

static void write_cr3(uint32_t value) {
	__asm__ __volatile__("mov %0, %%cr3" :: "r"(value) : "memory");
}

static void premap_tables(uint32_t first, uint32_t end) {
	for (uint32_t pde_i = first; pde_i < end; pde_i++) {
		if (boot_page_dir[pde_i] & PAGE_PRESENT) {
			continue;
		}
		
		uint32_t pgtable_phys = pmm_allocp();
		if (pgtable_phys == 0) {
			break;
		}
		
		boot_page_dir[pde_i] = pgtable_phys | PAGE_PRESENT | PAGE_RW;
		uint32_t* pgtable_virt = pte_get_table(pde_i);
		__asm__ __volatile__("invlpg (%0)" :: "r"(pgtable_virt) : "memory");
		memset(pgtable_virt, 0, PAGE_SIZE);
	}
}

void vmm_init(void) {
	for (uint32_t pde_i = 0; pde_i < 4; pde_i++) {
		boot_page_dir[pde_i] = 0;
	}

	premap_tables(KERNEL_PDE_START, KERNEL_PREMAP_END >> 22);
	premap_tables(VMALLOC_BASE >> 22, VMALLOC_END >> 22);

	__asm__ __volatile__("mov %%cr3, %%eax\n" "mov %%eax, %%cr3\n" ::: "eax");
}

int vmm_map(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags) {
	uint32_t pde_i = virt_addr >> 22;
	uint32_t pte_i = (virt_addr >> 12) & 0b1111111111;
	uint32_t* page_dir = current_page_dir();

	if (!(page_dir[pde_i] & PAGE_PRESENT)) {
		uint32_t pgtable_phys = pmm_allocp();
		if (pgtable_phys == 0) {
			return -1;
		}

		page_dir[pde_i] = pgtable_phys | PAGE_PRESENT | PAGE_RW | (flags & PAGE_USER);
		uint32_t* pgtable_virt = pte_get_table(pde_i);
		__asm__ __volatile__("invlpg (%0)" :: "r"(pgtable_virt) : "memory");
		memset(pgtable_virt, 0, 4096);
	} else if (flags & PAGE_USER) {
		/* User access requires permission at both paging levels. */
		page_dir[pde_i] |= PAGE_USER;
	}

	uint32_t* table = pte_get_table(pde_i);
	table[pte_i] = phys_addr | flags | PAGE_PRESENT;

	__asm__ __volatile__("invlpg (%0)" :: "r"(virt_addr) : "memory");
	return 0;
}

void vmm_unmap(uint32_t virt_addr) {
	uint32_t pde_i = virt_addr >> 22;
	uint32_t pte_i = (virt_addr >> 12) & 0b1111111111;
	uint32_t* page_dir = current_page_dir();

	if (!(page_dir[pde_i] & PAGE_PRESENT)) {
		return;
	}

	uint32_t* table = pte_get_table(pde_i);
	table[pte_i] = 0;

	__asm__ __volatile__("invlpg (%0)" :: "r"(virt_addr) : "memory");
}

void vmm_map_in(void* addr_space, uint32_t virt_addr, uint32_t phys_addr, uint32_t flags) {
	uint32_t target_cr3 = (uint32_t)addr_space;
	if (!target_cr3) {
		return;
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();

	if (target_cr3 != saved_cr3) {
		write_cr3(target_cr3);
	}
	vmm_map(virt_addr, phys_addr, flags);
	if (target_cr3 != saved_cr3) {
		write_cr3(saved_cr3);
	}

	irq_restore(saved_flags);
}

void vmm_map_in_run(void* addr_space, uint32_t virt_addr, const uint32_t* phys, uint32_t count, uint32_t flags) {
	uint32_t target_cr3 = (uint32_t)addr_space;
	if (!target_cr3 || !phys || count == 0) {
		return;
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();

	if (target_cr3 != saved_cr3) {
		write_cr3(target_cr3);
	}

	for (uint32_t i = 0; i < count; i++) {
		vmm_map(virt_addr + i * PAGE_SIZE, phys[i], flags);
	}

	if (target_cr3 != saved_cr3) {
		write_cr3(saved_cr3);
	}

	irq_restore(saved_flags);
}

void vmm_unmap_in(void* addr_space, uint32_t virt_addr) {
	uint32_t target_cr3 = (uint32_t)addr_space;
	if (!target_cr3) {
		return;
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();

	if (target_cr3 != saved_cr3) {
		write_cr3(target_cr3);
	}
	vmm_unmap(virt_addr);
	if (target_cr3 != saved_cr3) {
		write_cr3(saved_cr3);
	}

	irq_restore(saved_flags);
}

uint32_t vmm_get_phys(uint32_t virt_addr) {
	uint32_t pde_i = virt_addr >> 22;
	uint32_t pte_i = (virt_addr >> 12) & 0b1111111111;
	uint32_t* page_dir = current_page_dir();

	if (!(page_dir[pde_i] & PAGE_PRESENT)) {
		return 0;
	}

	uint32_t* table = pte_get_table(pde_i);
	if (!(table[pte_i] & PAGE_PRESENT)) {
		return 0;
	}

	return table[pte_i] & ~0xFFF;
}

uint32_t vmm_get_pte(uint32_t virt_addr) {
	uint32_t pde_i = virt_addr >> 22;
	uint32_t pte_i = (virt_addr >> 12) & 0x3FF;

	if (!(current_page_dir()[pde_i] & PAGE_PRESENT)) {
		return 0;
	}

	return pte_get_table(pde_i)[pte_i];
}

void* vmm_get_kernel_page_dir(void) {
	return (void*)((uint32_t)boot_page_dir - KERNEL_VIRT_OFFSET);
}

void vmm_get_user_usage(void* addr_space, vmm_usage_t* out) {
	if (!out) {
		return;
	}

	out->rss_pages = 0;
	out->pt_pages = 0;
	out->vm_pages = 0;

	uint32_t dir_phys = (uint32_t)addr_space;
	if (!dir_phys) {
		return;
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();
	if (dir_phys != saved_cr3) {
		write_cr3(dir_phys);
	}

	uint32_t* page_dir = current_page_dir();

	out->pt_pages = 1;

	for (uint32_t i = 0; i < KERNEL_PDE_START; i++) {
		if (!(page_dir[i] & PAGE_PRESENT)) {
			continue;
		}

		out->pt_pages++;

		uint32_t* table = pte_get_table(i);
		for (uint32_t j = 0; j < PAGE_DIR_ENTRIES; j++) {
			if (table[j]) {
				out->vm_pages++;
			}
			
			if (table[j] & PAGE_PRESENT) {
				out->rss_pages++;
			}
		}
	}

	if (dir_phys != saved_cr3) {
		write_cr3(saved_cr3);
	}
	irq_restore(saved_flags);
}

void vmm_destroy_page_dir(void* addr_space) {
	uint32_t dir_phys = (uint32_t)addr_space;
	if (!dir_phys || dir_phys == (uint32_t)vmm_get_kernel_page_dir()) {
		return; // never free the kernel address space
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();
	if (dir_phys != saved_cr3) {
		write_cr3(dir_phys);
	}

	uint32_t* page_dir = current_page_dir();
	for (uint32_t i = 0; i < KERNEL_PDE_START; i++) {
		if (!(page_dir[i] & PAGE_PRESENT)) {
			continue;
		}

		uint32_t* table = pte_get_table(i);
		for (uint32_t j = 0; j < 1024; j++) {
			if ((table[j] & PAGE_PRESENT) && !(table[j] & PAGE_SHARED)) {
				pmm_freep(table[j] & ~0xFFF);
			}
		}

		pmm_freep(page_dir[i] & ~0xFFF);
		page_dir[i] = 0;
	}

	if (dir_phys != saved_cr3) {
		write_cr3(saved_cr3);
	}
	irq_restore(saved_flags);

	pmm_freep(dir_phys);
}

void* vmm_create_page_dir(void) {
	uint32_t page_dir_phys = pmm_allocp();
	klog(KLOG_INFO, "new page dir phys = 0x%x\n", page_dir_phys);
	if (page_dir_phys == 0) {
		return nullptr;
	}

	/*
	 * The new directory cannot be reached through its recursive entry until it
	 * becomes active.  Temporarily map its physical frame in the current
	 * kernel address space to initialize it.
	 */
	vmm_map(PAGE_DIR_TEMP_MAP, page_dir_phys, PAGE_RW);
	uint32_t* page_dir = (uint32_t*)PAGE_DIR_TEMP_MAP;
	memset(page_dir, 0, PAGE_SIZE);

	/* Every process shares the higher-half kernel mappings, never user space. */
	uint32_t* active_page_dir = current_page_dir();
	for (uint32_t i = KERNEL_PDE_START; i < RECURSIVE_PDE_INDEX; i++) {
		page_dir[i] = active_page_dir[i];
	}

	/* Make the recursive mapping refer to this directory, not the kernel one. */
	page_dir[RECURSIVE_PDE_INDEX] = page_dir_phys | PAGE_PRESENT | PAGE_RW;
	vmm_unmap(PAGE_DIR_TEMP_MAP);

	/*
	 * An inactive directory has no stable virtual address.  Return its physical
	 * address as an opaque address-space handle; it is the value to load in CR3.
	 */
	return (void*)page_dir_phys;
}

static uint32_t* vmm_table_for(uint32_t virt, uint32_t flags) {
	uint32_t pde_i = virt >> 22;
	uint32_t* page_dir = current_page_dir();
	uint32_t* table = pte_get_table(pde_i);

	if (!(page_dir[pde_i] & PAGE_PRESENT)) {
		uint32_t pgtable_phys = pmm_allocp();
		if (pgtable_phys == 0) {
			return nullptr;
		}

		page_dir[pde_i] = pgtable_phys | PAGE_PRESENT | PAGE_RW | (flags & PAGE_USER);
		__asm__ __volatile__("invlpg (%0)" :: "r"(table) : "memory");
		memset(table, 0, PAGE_SIZE);
	} else if (flags & PAGE_USER) {
		page_dir[pde_i] |= PAGE_USER;
	}

	return table;
}

int vmm_reserve_run(uint32_t virt, uint32_t count, uint32_t flags) {
	uint32_t saved_flags = irq_save_disable();

	for (uint32_t i = 0; i < count; i++) {
		uint32_t v = virt + i * PAGE_SIZE;
		uint32_t* table = vmm_table_for(v, flags);
		if (!table) {
			for (uint32_t j = 0; j < i; j++) {
				uint32_t u = virt + j * PAGE_SIZE;
				if (vmm_get_phys(u) == 0) {
					vmm_unmap(u);
				}
			}
			
			irq_restore(saved_flags);
			return -1;
		}

		uint32_t pte_i = (v >> 12) & 0x3FF;
		if (!(table[pte_i] & PAGE_PRESENT)) {
			table[pte_i] = PAGE_LAZY | (flags & (PAGE_RW | PAGE_USER));
		}
	}

	irq_restore(saved_flags);
	return 0;
}

int vmm_reserve_run_in(void* addr_space, uint32_t virt, uint32_t count, uint32_t flags) {
	uint32_t target_cr3 = (uint32_t)addr_space;
	if (!target_cr3) {
		return -1;
	}

	uint32_t saved_flags = irq_save_disable();
	uint32_t saved_cr3 = read_cr3();

	if (target_cr3 != saved_cr3) {
		write_cr3(target_cr3);
	}
	
	int rc = vmm_reserve_run(virt, count, flags);
	if (target_cr3 != saved_cr3) {
		write_cr3(saved_cr3);
	}

	irq_restore(saved_flags);
	return rc;
}

int vmm_fault_in(uint32_t virt) {
	uint32_t pde_i = virt >> 22;
	uint32_t pte_i = (virt >> 12) & 0x3FF;
	uint32_t page = virt & ~(uint32_t)(PAGE_SIZE - 1);

	uint32_t saved_flags = irq_save_disable();
	int rc = VMM_FAULT_BAD;

	if (current_page_dir()[pde_i] & PAGE_PRESENT) {
		uint32_t* table = pte_get_table(pde_i);
		uint32_t pte = table[pte_i];

		if (pte & PAGE_PRESENT) {
			rc = VMM_FAULT_OK;
		} else if ((pte & PAGE_LAZY) && (pte & PAGE_USER)) {
			uint32_t frame = pmm_allocp();
			if (frame == 0) {
				rc = VMM_FAULT_NOMEM;
			} else {
				table[pte_i] = frame | PAGE_PRESENT | PAGE_RW;
				__asm__ __volatile__("invlpg (%0)" :: "r"(page) : "memory");
				memset((void*)page, 0, PAGE_SIZE);
				table[pte_i] = frame | PAGE_PRESENT | (pte & (PAGE_RW | PAGE_USER));
				__asm__ __volatile__("invlpg (%0)" :: "r"(page) : "memory");
				rc = VMM_FAULT_OK;
			}
		}
	}

	irq_restore(saved_flags);
	return rc;
}

/* Walk [begin, end) one page at a time looking for the first run of `count`
 * unmapped pages, returning its start or 0. Single linear pass with a run-length
 * counter, so a run already in progress at `begin` is picked up rather than
 * requiring the run to start exactly there. A PDE that is absent is treated as
 * 1024 free pages without touching a page table. */
static uint32_t vmm_scan_free(uint32_t begin, uint32_t end, uint32_t count) {
	if (begin >= end || count == 0) {
		return 0;
	}

	uint32_t start_pde = begin >> 22;
	uint32_t start_pte = (begin >> 12) & 0x3FF;
	uint32_t end_pde = end >> 22;
	uint32_t end_pte = (end >> 12) & 0x3FF;
	uint32_t run_start = 0;
	uint32_t run_len = 0;

	for (uint32_t pde_i = start_pde; pde_i <= end_pde && pde_i < KERNEL_PDE_START; pde_i++) {
		uint32_t* page_dir = current_page_dir();
		uint32_t* table = (page_dir[pde_i] & PAGE_PRESENT) ? pte_get_table(pde_i) : NULL;
		uint32_t pte_lo = (pde_i == start_pde) ? start_pte : 0;
		uint32_t pte_hi = (pde_i == end_pde) ? end_pte : PAGE_DIR_ENTRIES;

		for (uint32_t pte_i = pte_lo; pte_i < pte_hi; pte_i++) {
			if (table && table[pte_i]) {
				run_len = 0;
				continue;
			}

			if (run_len == 0) {
				run_start = (pde_i << 22) | (pte_i << 12);
			}
			if (++run_len == count) {
				return run_start;
			}
		}
	}

	return 0;
}

uint32_t vmm_find_free_run(uint32_t hint, uint32_t count) {
	if (count == 0) {
		return 0;
	}

	/* begin always lands inside user space: an absent, out-of-range, or
	 * misaligned hint degrades to "search the whole range" rather than to a
	 * bogus start address. Never scan below USER_SPACE_BASE -- those pages
	 * either belong to nothing or are not valid user pointers. */
	uint32_t begin = USER_SPACE_BASE;
	if (hint != 0 && hint >= USER_SPACE_BASE && hint < USER_SPACE_END) {
		begin = hint & ~(uint32_t)(PAGE_SIZE - 1);
	}

	uint32_t run = vmm_scan_free(begin, USER_SPACE_END, count);
	if (run != 0 || begin == USER_SPACE_BASE) {
		return run;
	}

	/* Nothing above the hint -- look below it, so a bad hint costs a scan
	 * rather than a failed request. */
	return vmm_scan_free(USER_SPACE_BASE, begin, count);
}

int vmm_unmap_run_free(uint32_t virt, uint32_t count) {
	uint32_t saved_flags = irq_save_disable();

	for (uint32_t i = 0; i < count; i++) {
		uint32_t v = virt + i * PAGE_SIZE;
		uint32_t pte = vmm_get_pte(v);
		vmm_unmap(v);
		if ((pte & PAGE_PRESENT) && !(pte & PAGE_SHARED)) {
			pmm_freep(pte & ~0xFFF);
		}
	}

	irq_restore(saved_flags);
	return 0;
}
