/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/memman/vmalloc.h>
#include <stdint.h>
#include <kernel/klog.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/irq.h>

#define VM_FREE_MAX 256

typedef struct {
	uint32_t vaddr;
	uint32_t npages;
} vm_free_t;

static uint32_t vmalloc_next;
static vm_free_t vmfree[VM_FREE_MAX];
static uint32_t vmfree_count;

void vmalloc_init(void) {
	vmalloc_next = VMALLOC_BASE;
	vmfree_count = 0;
}

void vmalloc_get_stats(vmalloc_stats_t* s) {
	uint32_t f = irq_save_disable();
	
	s->capacity = (VMALLOC_END - VMALLOC_BASE) / PAGE_SIZE;
	s->high_water = (vmalloc_next - VMALLOC_BASE) / PAGE_SIZE;
	
	uint32_t freed = 0;
	for (uint32_t i = 0; i < vmfree_count; i++) {
		freed += vmfree[i].npages;
	}
	
	s->in_use = s->high_water - freed;
	s->free_ranges = vmfree_count;
	
	irq_restore(f);
}

static void vmfree_insert(uint32_t vaddr, uint32_t npages) {
	if (npages == 0) {
		return;
	}
	uint32_t lo = vaddr;
	uint32_t hi = vaddr + npages * PAGE_SIZE;
	for (uint32_t i = 0; i < vmfree_count; ) {
		uint32_t e_start = vmfree[i].vaddr;
		uint32_t e_end = e_start + vmfree[i].npages * PAGE_SIZE;
		if (e_end >= lo && e_start <= hi) {
			if (e_start < lo) {
				lo = e_start;
			}
			
			if (e_end > hi) {
				hi = e_end;
			}
			
			vmfree[i] = vmfree[--vmfree_count];
			i = 0;
		} else {
			i++;
		}
	}
	
	if (vmfree_count >= VM_FREE_MAX) {
		klog(KLOG_WARN, "vmalloc: free list overflow, dropping range %p\n", (void*)lo);
		return;
	}
	
	vmfree[vmfree_count].vaddr = lo;
	vmfree[vmfree_count].npages = (hi - lo) / PAGE_SIZE;
	vmfree_count++;
}

static uint32_t vmfree_take(uint32_t npages) {
	int best = -1;
	for (uint32_t i = 0; i < vmfree_count; i++) {
		if (vmfree[i].npages >= npages &&
		    (best < 0 || vmfree[i].npages < vmfree[best].npages)) {
			best = (int)i;
		}
	}
	
	if (best < 0) {
		return 0;
	}
	
	uint32_t vaddr = vmfree[best].vaddr;
	if (vmfree[best].npages == npages) {
		vmfree[best] = vmfree[--vmfree_count];
	} else {
		vmfree[best].vaddr += npages * PAGE_SIZE;
		vmfree[best].npages -= npages;
	}
	
	return vaddr;
}

void* vmalloc_pg(void) {
	return vmalloc_pages(1);
}

void* vmalloc_pages(uint32_t npages) {
	if (npages == 0 || npages > 65536) {
		return nullptr;
	}

	uint32_t flags = irq_save_disable();
	uint32_t base = vmfree_take(npages);

	if (base == 0) {
		if (vmalloc_next > VMALLOC_END || npages > (VMALLOC_END - vmalloc_next) / PAGE_SIZE) {
			klog(KLOG_WARN, "vmalloc: heap exhausted for %u pages\n", npages);
			irq_restore(flags);
			return nullptr;
		}
		
		base = vmalloc_next;
		vmalloc_next += npages * PAGE_SIZE;
	}

	for (uint32_t i = 0; i < npages; i++) {
		uint32_t phys = memman_alloc_frame();
		if (phys == 0) {
			for (uint32_t j = 0; j < i; j++) {
				uint32_t mapped = memman_get_phys(base + j * PAGE_SIZE);
				memman_unmap(base + j * PAGE_SIZE);
				memman_free_frame(mapped);
			}
			
			vmfree_insert(base, i);
			vmfree_insert(base + i * PAGE_SIZE, npages - i);
			irq_restore(flags);
			return nullptr;
		}
		
		memman_map(base + i * PAGE_SIZE, phys, MEMMAN_PRESENT | MEMMAN_RW);
	}

	irq_restore(flags);

	return (void*)base;
}

void vmalloc_free_pages(void* addr, uint32_t npages) {
	for (uint32_t i = 0; i < npages; i++) {
		vmalloc_free((void*)((uint32_t)addr + i * PAGE_SIZE));
	}
}

void vmalloc_free(void* addr) {
	uint32_t virt = (uint32_t)addr;
	if ((virt & PAGE_MASK) != 0) {
		return;
	}

	uint32_t flags = irq_save_disable();
	uint32_t phys = memman_get_phys(virt);
	if (phys == 0) {
		irq_restore(flags);
		return;
	}

	memman_unmap(virt);
	memman_free_frame(phys);
	vmfree_insert(virt, 1);
	irq_restore(flags);
}