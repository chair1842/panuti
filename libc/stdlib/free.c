/* SPDX-License-Identifier: BSD-3-Clause */

#if !defined (__is_libk)

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <panuti/mmap.h>
#include "malloc_private.h"

void free(void* ptr) {
	struct block* b;
	struct region* r;
	uint8_t* base;
	uint8_t* limit;
	uint32_t total;

	if (!ptr) {
		return;
	}

	b = (struct block*)((uint8_t*)ptr - BLOCK_HDR);
	r = heap_region_of(b);
	if (!r) {
		return;
	}

	base = (uint8_t*)r->base;
	limit = base + r->brk;
	total = BLOCK_SIZE(b);
	b->size = total;

	if (b->prev_size != 0 && (uint8_t*)b - (size_t)b->prev_size >= base) {
		struct block* prev = (struct block*)((uint8_t*)b - (size_t)b->prev_size);
		if (!BLOCK_USED(prev)) {
			heap_flist_remove(r, prev);
			prev->size = BLOCK_SIZE(prev) + total;
			b = prev;
			total = prev->size;
		}
	}

	{
		struct block* next = (struct block*)((uint8_t*)b + total);
		if ((uint8_t*)next < limit && !BLOCK_USED(next)) {
			heap_flist_remove(r, next);
			total += BLOCK_SIZE(next);
			b->size = total;
		}
	}

	{
		struct block* after = (struct block*)((uint8_t*)b + total);
		if ((uint8_t*)after < limit) {
			after->prev_size = total;
		}
	}

	if (b->prev_size == 0 && BLOCK_SIZE(b) == r->brk) {
		uint32_t idx = (uint32_t)(r - heap_regions);
		uint32_t total = r->size;
		void* base = (void*)(uintptr_t)r->base;

		if (idx < heap_region_count) {
			heap_regions[idx] = heap_regions[heap_region_count - 1];
			heap_region_count--;
		}
		
		munmap(base, (size_t)total);
		return;
	}

	heap_flist_insert(r, b);
}

#endif
