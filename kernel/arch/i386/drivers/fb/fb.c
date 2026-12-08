/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/fb/fb.h>
#include "../../multiboot2.h"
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
	if (!kernel_fb.present || kernel_fb.addr == 0 || kernel_fb.pitch == 0 || kernel_fb.height == 0) {
		return -1;
	}

	kernel_fb.size = (size_t)kernel_fb.pitch * (size_t)kernel_fb.height;
	uint32_t pages = (uint32_t)((kernel_fb.size + PAGE_MASK) / PAGE_SIZE);
	kernel_fb.back = (uint8_t*)vmalloc_pages(pages);
	if (!kernel_fb.back) {
		klog(KLOG_WARN, "fb: failed to allocate backbuffer (%u pages)\n", pages);
		return -1;
	}

	uint32_t phys_base = (uint32_t)kernel_fb.addr & ~PAGE_MASK;
	uint32_t offset = (uint32_t)kernel_fb.addr & PAGE_MASK;
	uint32_t map_pages = (uint32_t)((kernel_fb.size + offset + PAGE_MASK) / PAGE_SIZE);
	for (uint32_t i = 0; i < map_pages; i++) {
		memman_map(FB_MAP_BASE + i * PAGE_SIZE, phys_base + i * PAGE_SIZE, MEMMAN_PRESENT | MEMMAN_RW);
	}
	
	kernel_fb.front = (uint8_t*)(FB_MAP_BASE + offset);

	memset(kernel_fb.back, 0, kernel_fb.size);
	fb_flip();

	klog(KLOG_INFO, "fb: backbuffer ready (%u bytes)\n", (uint32_t)kernel_fb.size);
	return 0;
}

void fb_flip(void) {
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
