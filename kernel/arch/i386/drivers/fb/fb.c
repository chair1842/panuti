/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/fb/fb.h>
#include "../../multiboot2.h"
#include "../../mtrr.h"
#include <kernel/klog.h>
#include <kernel/memman/vmalloc.h>
#include <kernel/memman/memman.h>
#include <kernel/memman/layout.h>
#include <string.h>

kernel_fb_t kernel_fb;

static multiboot2_tag_t* mb2_first_tag(const multiboot2_info_t* mbi) {
	return (multiboot2_tag_t*)((uint8_t*)mbi + 8);
}

static multiboot2_tag_t* mb2_next_tag(const multiboot2_tag_t* tag) {
	return (multiboot2_tag_t*)((uint8_t*)tag + ((tag->size + 7) & ~7u));
}

void fb_init(const void* mbiptr) {
	const multiboot2_info_t* mbi = (const multiboot2_info_t*)mbiptr;
	memset(&kernel_fb, 0, sizeof(kernel_fb));

	if (!mbi) {
		return;
	}

	for (multiboot2_tag_t* tag = mb2_first_tag(mbi);
		tag->type != MULTIBOOT2_TAG_TYPE_END && (uint8_t*)tag < (uint8_t*)mbi + mbi->total_size;
		tag = mb2_next_tag(tag)
	) {
		if (tag->type != MULTIBOOT2_TAG_TYPE_FRAMEBUFFER) {
			continue;
		}

		multiboot2_tag_framebuffer_t* fb = (multiboot2_tag_framebuffer_t*)tag;
		kernel_fb.addr = fb->framebuffer_addr;
		kernel_fb.pitch = fb->framebuffer_pitch;
		kernel_fb.width = fb->framebuffer_width;
		kernel_fb.height = fb->framebuffer_height;
		kernel_fb.bpp = fb->framebuffer_bpp;
		kernel_fb.type = fb->framebuffer_type;
		kernel_fb.present = 1;

		if (fb->framebuffer_type == MULTIBOOT2_FRAMEBUFFER_TYPE_RGB) {
			kernel_fb.red_pos = fb->framebuffer_red_field_position;
			kernel_fb.red_size = fb->framebuffer_red_mask_size;
			kernel_fb.green_pos = fb->framebuffer_green_field_position;
			kernel_fb.green_size = fb->framebuffer_green_mask_size;
			kernel_fb.blue_pos = fb->framebuffer_blue_field_position;
			kernel_fb.blue_size = fb->framebuffer_blue_mask_size;
		}

		klog(KLOG_INFO, "fb: %ux%ux%u addr=0x%x pitch=%u type=%u\n",
			kernel_fb.width, kernel_fb.height, kernel_fb.bpp,
			(uint32_t)kernel_fb.addr, kernel_fb.pitch, kernel_fb.type
		);
		
		return;
	}

	klog(KLOG_WARN, "fb: no framebuffer provided by bootloader\n");
}

int fb_init_buffer(void) {
	if (
		!kernel_fb.present ||
		kernel_fb.addr == 0 ||
		kernel_fb.height == 0 ||
		kernel_fb.bpp == 0 ||
		kernel_fb.pitch == 0 ||
		kernel_fb.width == 0 ||
		kernel_fb.bpp > 32
	) {
		return -1;
	}

	uint64_t min_pitch = ((uint64_t)kernel_fb.width * kernel_fb.bpp + 7u) / 8u;
	uint64_t size64 = (uint64_t)kernel_fb.pitch * kernel_fb.height;
	uint64_t addr64 = kernel_fb.addr;
	
	if (
		kernel_fb.pitch < min_pitch ||
		size64 == 0 ||
		size64 > (uint64_t)(~(size_t)0) ||
		addr64 > UINT32_MAX ||
		size64 - 1u > (uint64_t)UINT32_MAX - addr64
	) {
		klog(KLOG_WARN, "fb: invalid framebuffer geometry or address\n");
		return -1;
	}

	mtrr_wc_add((uint32_t)addr64, size64);

	uint32_t phys_base = (uint32_t)(addr64 & ~(uint64_t)PAGE_MASK);
	uint32_t offset = (uint32_t)(addr64 & PAGE_MASK);
	if (phys_base == 0) {
		klog(KLOG_WARN, "fb: refusing framebuffer mapping of physical page zero\n");
		return -1;
	}

	uint64_t pages64 = (size64 + PAGE_MASK) / PAGE_SIZE;
	uint64_t map_pages64 = (size64 + offset + PAGE_MASK) / PAGE_SIZE;
	uint64_t map_bytes64 = map_pages64 * PAGE_SIZE;
	
	if (
		pages64 == 0 ||
		pages64 > UINT32_MAX ||
		map_pages64 == 0 ||
		map_pages64 > UINT32_MAX ||
		(uint64_t)FB_MAP_BASE + map_bytes64 > (1ULL << 32)
	) {
		klog(KLOG_WARN, "fb: framebuffer mapping range is too large\n");
		return -1;
	}

	uint32_t pages = (uint32_t)pages64;
	uint32_t map_pages = (uint32_t)map_pages64;
	uint8_t* back = (uint8_t*)vmalloc_pages(pages);
	if (!back) {
		klog(KLOG_WARN, "fb: failed to allocate backbuffer (%u pages)\n", pages);
		return -1;
	}

	uint32_t mapped = 0;
	for (uint32_t i = 0; i < map_pages; i++) {
		uint32_t virt = FB_MAP_BASE + i * PAGE_SIZE;
		uint32_t phys = phys_base + i * PAGE_SIZE;
		if (memman_map(virt, phys, MEMMAN_PRESENT | MEMMAN_RW) != 0) {
			klog(KLOG_WARN, "fb: failed to map framebuffer page %u\n", i);
			goto fail_mapping;
		}
		
		mapped++;
	}

	kernel_fb.size = (size_t)size64;
	kernel_fb.back = back;
	kernel_fb.front = (uint8_t*)(FB_MAP_BASE + offset);
	memset(kernel_fb.back, 0, pages * PAGE_SIZE);
	fb_flip_all();

	klog(KLOG_INFO, "fb: backbuffer ready (%u bytes)\n", (uint32_t)kernel_fb.size);
	return 0;

fail_mapping:
	while (mapped > 0) {
		mapped--;
		memman_unmap(FB_MAP_BASE + mapped * PAGE_SIZE);
	}
	
	vmalloc_free_pages(back, pages);
	kernel_fb.back = NULL;
	kernel_fb.front = NULL;
	kernel_fb.size = 0;
	return -1;
}

static int dirty_x0;
static int dirty_x1;
static int dirty_y0;
static int dirty_y1;

void fb_mark_dirty(int x, int y, int w, int h) {
	if (x < 0) {
		w += x;
		x = 0;
	}

	if (y < 0) {
		h += y;
		y = 0;
	}

	if (x + w > (int)kernel_fb.width) {
		w = (int)kernel_fb.width - x;
	}

	if (y + h > (int)kernel_fb.height) {
		h = (int)kernel_fb.height - y;
	}

	if (w <= 0 || h <= 0) {
		return;
	}

	if (dirty_x1 <= dirty_x0 || dirty_y1 <= dirty_y0) {
		dirty_x0 = x;
		dirty_x1 = x + w;
		dirty_y0 = y;
		dirty_y1 = y + h;
		return;
	}

	if (x < dirty_x0) {
		dirty_x0 = x;
	}

	if (x + w > dirty_x1) {
		dirty_x1 = x + w;
	}

	if (y < dirty_y0) {
		dirty_y0 = y;
	}

	if (y + h > dirty_y1) {
		dirty_y1 = y + h;
	}
}

void fb_flip(void) {
	if (dirty_x1 > dirty_x0 && dirty_y1 > dirty_y0) {
		fb_flip_rect((uint32_t)dirty_x0, (uint32_t)dirty_y0, (uint32_t)dirty_x1, (uint32_t)dirty_y1);
	}

	dirty_x0 = 0;
	dirty_x1 = 0;
	dirty_y0 = 0;
	dirty_y1 = 0;
}

void fb_flip_all(void) {
	dirty_x0 = 0;
	dirty_x1 = 0;
	dirty_y0 = 0;
	dirty_y1 = 0;

	if (!kernel_fb.back || !kernel_fb.front || kernel_fb.size == 0) {
		return;
	}

	fb_copy(kernel_fb.front, kernel_fb.back, kernel_fb.size);
}

void fb_flip_rows(uint32_t y0, uint32_t y1) {
	if (!kernel_fb.back || !kernel_fb.front || kernel_fb.size == 0) {
		return;
	}

	if (y1 > kernel_fb.height) {
		y1 = kernel_fb.height;
	}

	if (y0 >= y1) {
		return;
	}

	size_t off = (size_t)y0 * kernel_fb.pitch;
	fb_copy(kernel_fb.front + off, kernel_fb.back + off, (size_t)(y1 - y0) * kernel_fb.pitch);
}

void fb_flip_rect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
	if (!kernel_fb.back || !kernel_fb.front || kernel_fb.size == 0) {
		return;
	}

	if (x1 > kernel_fb.width) {
		x1 = kernel_fb.width;
	}

	if (y1 > kernel_fb.height) {
		y1 = kernel_fb.height;
	}

	if (x0 >= x1 || y0 >= y1) {
		return;
	}

	if (x0 == 0 && x1 == kernel_fb.width && kernel_fb.pitch == kernel_fb.width * 4) {
		size_t off = (size_t)y0 * kernel_fb.pitch;
		fb_copy(kernel_fb.front + off, kernel_fb.back + off, (size_t)(y1 - y0) * kernel_fb.pitch);
		return;
	}

	size_t row_bytes = (size_t)(x1 - x0) * 4;
	for (uint32_t y = y0; y < y1; y++) {
		size_t off = (size_t)y * kernel_fb.pitch + (size_t)x0 * 4;
		fb_copy(kernel_fb.front + off, kernel_fb.back + off, row_bytes);
	}
}
