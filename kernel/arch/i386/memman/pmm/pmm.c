/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pmm.h"
#include <kernel/kpanic.h>
#include <kernel/klog.h>
#include <kernel/irq.h>
#include <kernel/memman/layout.h>
#include <stdint.h>
#include <string.h>

#define PMM_PAGE_SIZE PAGE_SIZE
#define PMM_PAGE_MASK PAGE_MASK

#define LOWMEM_START 0x0
#define LOWMEM_END 0x100000

#define KERNEL_START 0x100000
#ifndef KERNEL_END
extern uint32_t _kernel_end;
#define KERNEL_END ((uint32_t)&_kernel_end - KERNEL_VIRT_OFFSET)
#endif

#define PMM_PHYS_LIMIT 0x100000000ULL
#define PMM_IDENTITY_LIMIT 0x1000000
#define PMM_BITMAP_PDE (PMM_BITMAP_VIRT >> 22)
#define RECURSIVE_TABLE_BASE 0xFFC00000u

#define PAGE_PRESENT 0x1
#define PAGE_RW 0x2

#ifdef PMM_TEST_BITMAP
extern uint8_t* pmm_test_bitmap_base;
#define PMM_BITMAP_BOOT(phys) ((uint8_t*)pmm_test_bitmap_base)
#define PMM_BITMAP_HOME ((uint8_t*)pmm_test_bitmap_base)
#else
#define PMM_BITMAP_BOOT(phys) ((uint8_t*)(phys))
#define PMM_BITMAP_HOME ((uint8_t*)PMM_BITMAP_VIRT)

extern uint32_t boot_page_dir[1024];

static void map_bitmap_home(uint32_t phys) {
	uint32_t table_phys = pmm_allocp();
	if (table_phys == 0) {
		kpanic("PMM: no frame for the bitmap page table");
		return;
	}

	boot_page_dir[PMM_BITMAP_PDE] = table_phys | PAGE_PRESENT | PAGE_RW;

	uint32_t* table = (uint32_t*)(RECURSIVE_TABLE_BASE + PMM_BITMAP_PDE * 0x1000);
	memset(table, 0, 0x1000);
	table[0] = phys | PAGE_PRESENT | PAGE_RW;

	__asm__ __volatile__("invlpg (%0)" ::"r"(PMM_BITMAP_VIRT) : "memory");
}
#endif


#define PMM_WARN_LIMIT 4

static uint8_t* bitmap;
static uint32_t bitmap_frames;
static uint32_t next_free_page;
static uint32_t rejected_ops;

static uint32_t free_frames;
static uint32_t managed_frames;
static uint32_t double_frees;

uint32_t init_module_phys_start = 0;
uint32_t init_module_phys_end = 0;

static inline bool page_in_range(uint32_t page) {
	return page < bitmap_frames;
}

static void pmm_reject(const char* op, uint32_t page) {
	if (rejected_ops < PMM_WARN_LIMIT) {
		klog(KLOG_WARN, "pmm: %s ignored out-of-range frame %u (capacity %u)\n", op, page, bitmap_frames);
	} else if (rejected_ops == PMM_WARN_LIMIT) {
		klog(KLOG_WARN, "pmm: further out-of-range %s calls suppressed\n", op);
	}
	
	rejected_ops++;
}

// set the bit for a page in the bitmap to 1, marking it free.
void pmm_clrp(uint32_t page) {
	if (!page_in_range(page)) {
		pmm_reject("pmm_clrp", page);
		return;
	}
	
	if (bitmap[page / 8] & (1 << (page % 8))) {
		double_frees++;
		return;
	}
	
	bitmap[page / 8] |= (1 << (page % 8));
	free_frames++;
}

// set the bit for a page in the bitmap to 0, marking it used.
void pmm_setp(uint32_t page) {
	if (!page_in_range(page)) {
		pmm_reject("pmm_setp", page);
		return;
	}
	
	if (!(bitmap[page / 8] & (1 << (page % 8)))) {
		return;
	}
	
	bitmap[page / 8] &= ~(1 << (page % 8));
	free_frames--;
}

uint32_t pmm_nframes(void) {
	return bitmap_frames;
}

uint32_t pmm_bitmap_bytes(void) {
	return (bitmap_frames + 7) / 8;
}

uint32_t pmm_rejects(void) {
	return rejected_ops;
}

uint32_t pmm_free_frames(void) {
	return free_frames;
}

uint32_t pmm_total_frames(void) {
	return managed_frames;
}

uint32_t pmm_double_frees(void) {
	return double_frees;
}

static inline uint64_t mmap_clamped_end(const multiboot2_mmap_entry_t* entry) {
	uint64_t end = entry->addr + entry->len;
	return end > PMM_PHYS_LIMIT ? PMM_PHYS_LIMIT : end;
}

static multiboot2_tag_t* mb2_first_tag(multiboot2_info_t* mbi) {
	return (multiboot2_tag_t*)((uint8_t*)mbi + 8);
}

static multiboot2_tag_t* mb2_next_tag(multiboot2_tag_t* tag) {
	return (multiboot2_tag_t*)((uint8_t*)tag + ((tag->size + 7) & ~7u));
}

static multiboot2_tag_mmap_t* mb2_find_mmap(multiboot2_info_t* mbi) {
	for (
		multiboot2_tag_t* tag = mb2_first_tag(mbi);
		tag->type != MULTIBOOT2_TAG_TYPE_END && (uint8_t*)tag < (uint8_t*)mbi + mbi->total_size;
		tag = mb2_next_tag(tag)
	) {
		if (tag->type == MULTIBOOT2_TAG_TYPE_MMAP) {
			return (multiboot2_tag_mmap_t*)tag;
		}
	}
	return nullptr;
}

static inline uint32_t carve_skip(uint32_t start, uint32_t limit, uint32_t skip_start, uint32_t skip_end) {
	if (start >= skip_start && start < skip_end && skip_end <= limit) {
		uint32_t past = (skip_end + PMM_PAGE_MASK) & ~PMM_PAGE_MASK;
		return past <= limit ? past : limit;
	}
	
	return start;
}

static bool carve_place(
	uint32_t nbytes,
	multiboot2_tag_mmap_t* mmap,
	uint32_t mod_start,
	uint32_t mod_end,
	uint32_t mbi_start,
	uint32_t mbi_end,
	uint32_t* out_phys
) {
	if (nbytes == 0 || !mmap || mmap->entry_size == 0) {
		return false;
	}

	uint8_t* start = (uint8_t*)mmap + sizeof(*mmap);
	uint8_t* endp = (uint8_t*)mmap + mmap->size;
	for (uint8_t* p = start; p + mmap->entry_size <= endp; p += mmap->entry_size) {
		multiboot2_mmap_entry_t* entry = (multiboot2_mmap_entry_t*)p;
		if (entry->type != MULTIBOOT2_MMAP_AVAILABLE || entry->addr >= PMM_PHYS_LIMIT) {
			continue;
		}

		uint64_t end = mmap_clamped_end(entry);
		if (end <= LOWMEM_END) {
			continue;
		}

		uint32_t limit = (uint32_t)end;
		if (limit > PMM_IDENTITY_LIMIT) {
			limit = PMM_IDENTITY_LIMIT;
		}

		uint32_t base = LOWMEM_END;
		base = carve_skip(base, limit, KERNEL_START, KERNEL_END);
		base = carve_skip(base, limit, mod_start, mod_end);
		base = (base + PMM_PAGE_MASK) & ~PMM_PAGE_MASK;
		base = carve_skip(base, limit, mbi_start & ~PMM_PAGE_MASK, mbi_end);
		base = (base + PMM_PAGE_MASK) & ~PMM_PAGE_MASK;

		if (limit > base && (uint64_t)(limit - base) >= nbytes) {
			*out_phys = base;
			return true;
		}
	}

	return false;
}

void pmm_init(multiboot2_info_t* mbi) {
	rejected_ops = 0;

	multiboot2_tag_mmap_t* mmap = mb2_find_mmap(mbi);
	if (!mmap) {
		kpanic("PMM: Memory map not provided by bootloader");
		return;
	}

	uint32_t mod_start = 0;
	uint32_t mod_end = 0;
	for (
		multiboot2_tag_t* tag = mb2_first_tag(mbi);
		tag->type != MULTIBOOT2_TAG_TYPE_END && (uint8_t*)tag < (uint8_t*)mbi + mbi->total_size;
		tag = mb2_next_tag(tag)
	) {
		if (tag->type == MULTIBOOT2_TAG_TYPE_MODULE) {
			multiboot2_tag_module_t* mod = (multiboot2_tag_module_t*)tag;
			mod_start = mod->mod_start;
			mod_end = mod->mod_end;
			break;
		}
	}

	uint64_t max_end = 0;
	uint8_t* mmap_start = (uint8_t*)mmap + sizeof(*mmap);
	uint8_t* mmap_end = (uint8_t*)mmap + mmap->size;
	
	for (uint8_t* p = mmap_start; p + mmap->entry_size <= mmap_end; p += mmap->entry_size) {
		multiboot2_mmap_entry_t* entry = (multiboot2_mmap_entry_t*)p;
		if (entry->type != MULTIBOOT2_MMAP_AVAILABLE || entry->addr >= PMM_PHYS_LIMIT) {
			continue;
		}
		
		uint64_t end = mmap_clamped_end(entry);
		if (end > max_end) {
			max_end = end;
		}
	}

	if (max_end == 0) {
		kpanic("PMM: bootloader reported no available memory");
		return;
	}

	bitmap_frames = (uint32_t)((max_end + PMM_PAGE_MASK) / PMM_PAGE_SIZE);
	uint32_t bitmap_bytes = pmm_bitmap_bytes();

	uint32_t mbi_start = (uint32_t)mbi;
	uint32_t mbi_end = mbi_start + mbi->total_size;

	uint32_t bitmap_phys = 0;
	if (!carve_place(bitmap_bytes, mmap, mod_start, mod_end, mbi_start, mbi_end, &bitmap_phys)) {
		kpanic("PMM: nowhere to place the frame bitmap");
		return;
	}

	bitmap = PMM_BITMAP_BOOT(bitmap_phys);
	memset(bitmap, 0, bitmap_bytes);

	for (uint8_t* p = mmap_start; p + mmap->entry_size <= mmap_end; p += mmap->entry_size) {
		multiboot2_mmap_entry_t* entry = (multiboot2_mmap_entry_t*)p;
		if (entry->type != MULTIBOOT2_MMAP_AVAILABLE || entry->addr >= PMM_PHYS_LIMIT) {
			continue;
		}

		uint64_t end = mmap_clamped_end(entry);
		uint32_t start_page = (uint32_t)(entry->addr / PMM_PAGE_SIZE);
		uint32_t end_page = (uint32_t)((end + PMM_PAGE_MASK) / PMM_PAGE_SIZE);

		for (uint32_t page = start_page; page < end_page; page++) {
			pmm_clrp(page);
		}
	}

	for (uint32_t page = LOWMEM_START / PMM_PAGE_SIZE; page < LOWMEM_END / PMM_PAGE_SIZE; page++) {
		pmm_setp(page);
	}
	
	for (uint32_t page = KERNEL_START / PMM_PAGE_SIZE; page < (KERNEL_END + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE; page++) {
		pmm_setp(page);
	}

	if (mod_end > mod_start) {
		for (
			multiboot2_tag_t* tag = mb2_first_tag(mbi);
			tag->type != MULTIBOOT2_TAG_TYPE_END && (uint8_t*)tag < (uint8_t*)mbi + mbi->total_size;
			tag = mb2_next_tag(tag)
		) {
			if (tag->type != MULTIBOOT2_TAG_TYPE_MODULE) {
				continue;
			}
			
			multiboot2_tag_module_t* mod = (multiboot2_tag_module_t*)tag;
			uint32_t start_page = mod->mod_start / PMM_PAGE_SIZE;
			uint32_t end_page = (mod->mod_end + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
			for (uint32_t page = start_page; page < end_page; page++) {
				pmm_setp(page);
			}
		}

		init_module_phys_start = mod_start;
		init_module_phys_end = mod_end;
	}

	for (uint32_t page = mbi_start / PMM_PAGE_SIZE; page < (mbi_end + PMM_PAGE_MASK) / PMM_PAGE_SIZE; page++) {
		pmm_setp(page);
	}

	uint32_t self_start = bitmap_phys / PMM_PAGE_SIZE;
	uint32_t self_end = (bitmap_phys + bitmap_bytes + PMM_PAGE_MASK) / PMM_PAGE_SIZE;
	for (uint32_t page = self_start; page < self_end; page++) {
		pmm_setp(page);
	}

	next_free_page = 0;

#ifndef PMM_TEST_BITMAP
	map_bitmap_home(bitmap_phys);
	bitmap = PMM_BITMAP_HOME;
#endif

	managed_frames = free_frames;
	double_frees = 0;

	klog(
		KLOG_INFO,
		"pmm: %u frames, %u bytes of bitmap at 0x%x, %u rejects\n",
		bitmap_frames, bitmap_bytes, bitmap_phys, rejected_ops
	);
}

uint32_t pmm_allocp(void) {
	uint32_t flags = irq_save_disable();
	uint32_t result = 0;

	for (uint32_t pass = 0; pass < 2 && result == 0; pass++) {
		for (uint32_t page = next_free_page; page < bitmap_frames; page++) {
			if (bitmap[page / 8] & (1 << (page % 8))) {
				next_free_page = page + 1;
				pmm_setp(page);
				result = page * PMM_PAGE_SIZE;
				break;
			}
		}

		if (result == 0) {
			next_free_page = 0;
		}
	}

	irq_restore(flags);

	return result;
}

void pmm_freep(uint32_t address) {
	if (address == 0) {
		return;
	}

	uint32_t page = address / PMM_PAGE_SIZE;
	if (!page_in_range(page)) {
		pmm_reject("pmm_freep", page);
		return;
	}

	uint32_t flags = irq_save_disable();

	if (page < next_free_page) {
		next_free_page = page;
	}

	pmm_clrp(page);
	irq_restore(flags);
}
