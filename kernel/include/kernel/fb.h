/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_FB_H
#define _KERNEL_FB_H

#include <stdint.h>
#include <stddef.h>
#include "../arch/i386/multiboot2.h"

typedef struct {
	uint64_t addr;
	uint32_t pitch;
	uint32_t width;
	uint32_t height;
	uint8_t bpp;
	uint8_t type;
	uint8_t red_pos;
	uint8_t red_size;
	uint8_t green_pos;
	uint8_t green_size;
	uint8_t blue_pos;
	uint8_t blue_size;
	uint8_t present;

	uint8_t* back;
	size_t size;
} kernel_fb_t;

extern kernel_fb_t kernel_fb;

void fb_init(multiboot2_info_t* mbi);
int fb_init_buffer(void);
void fb_flip(void);

#endif
