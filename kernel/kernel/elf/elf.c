/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/elf.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/mem/usr.h>
#include <string.h>

#define MAX_SEG_PAGES 256
#define MAX_SEG_SPAN_PAGES 4096

int elf_load_segments(addr_space_t addr_space, const void* elf_data, const elf_loadable_segment_t* segs, int nsegs) {
	for (int s = 0; s < nsegs; s++) {
		const elf_loadable_segment_t* seg = &segs[s];

		uint32_t vaddr  = (uint32_t)seg->vaddr;
		uint32_t offset = (uint32_t)seg->offset;
		uint32_t filesz = (uint32_t)seg->filesz;

		uint32_t page_start  = vaddr & ~(PAGE_SIZE - 1);
		uint32_t in_page_off = vaddr - page_start;

		uint64_t seg_span = (uint64_t)in_page_off + (uint64_t)seg->memsz;
		if (seg_span > (uint64_t)MAX_SEG_SPAN_PAGES * PAGE_SIZE) {
			return -1;
		}
		
		if ((uint64_t)vaddr + (uint64_t)seg->memsz > USER_SPACE_END) {
			return -1;
		}
		
		uint32_t total_pages = (uint32_t)((seg_span + PAGE_SIZE - 1) / PAGE_SIZE);

		uint32_t num_pages = 0;
		if (filesz != 0) {
			num_pages = (uint32_t)(((uint64_t)in_page_off + filesz + PAGE_SIZE - 1) / PAGE_SIZE);
		}

		if (num_pages > MAX_SEG_PAGES || num_pages > total_pages) {
			return -1;
		}

		uint32_t map_flags = MEMMAN_PRESENT | MEMMAN_USER;
		if (seg->flags & PF_W) {
			map_flags |= MEMMAN_RW;
		}
		uint32_t phys_frames[MAX_SEG_PAGES];

		uint32_t mapped = 0;
		for (uint32_t p = 0; p < num_pages; p++) {
			uint32_t phys = memman_alloc_frame();
			if (!phys) {
				for (uint32_t q = 0; q < mapped; q++) {
					memman_free_frame(phys_frames[q]);
				}

				return -1;
			}

			phys_frames[p] = phys;
			mapped++;
		}

		memman_map_in_run(addr_space, page_start, phys_frames, num_pages, map_flags);

		if (
			total_pages > num_pages &&
			memman_reserve_run_in(
				addr_space,
				page_start + num_pages * PAGE_SIZE,
				total_pages - num_pages, map_flags
			) != 0
		) {
			return -1;
		}

		for (uint32_t p = 0; p < num_pages; p++) {
			memman_map(ELF_LOAD_SCRATCH, phys_frames[p], MEMMAN_PRESENT | MEMMAN_RW);
			uint8_t* dst = (uint8_t*)ELF_LOAD_SCRATCH;
			uint32_t start = (p == 0) ? in_page_off : 0;

			memset(dst, 0, PAGE_SIZE);

			for (uint32_t off = start; off < PAGE_SIZE; off++) {
				uint32_t seg_byte = (p * PAGE_SIZE + off) - in_page_off;
				if (seg_byte >= filesz) {
					break;
				}

				dst[off] = ((const uint8_t*)elf_data)[offset + seg_byte];
			}

			memman_unmap(ELF_LOAD_SCRATCH);
		}
	}

	return 0;
}