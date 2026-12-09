/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_FB_H
#define _KERNEL_FB_H

#include <stdint.h>
#include <stddef.h>

typedef struct kernel_fb {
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
	uint8_t* front;
	size_t size;
} kernel_fb_t;

extern kernel_fb_t kernel_fb;

#define KERNEL_FB_TYPE_RGB 1u

static inline uint32_t fb_pack_rgb(uint32_t rgb) {
	return (((rgb >> 16) & 0xFFu) << kernel_fb.red_pos) |
	       (((rgb >> 8) & 0xFFu) << kernel_fb.green_pos) |
	       ((rgb & 0xFFu) << kernel_fb.blue_pos);
}

void fb_init(const void* mbi);
int fb_init_buffer(void);
void fb_mark_dirty(int x, int y, int w, int h);
void fb_flip(void);
void fb_flip_all(void);
void fb_flip_rows(uint32_t y0, uint32_t y1);
void fb_flip_rect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1);

// uhhh fuck it let's make merry, ill move this to libc memcpy later
static inline void fb_copy(void* dst, const void* src, size_t n) {
#if defined(__i386__) || defined(__x86_64__)
	size_t words = n >> 2;
	size_t rest = n & 3;
	__asm__ volatile ("cld; rep movsl" : "+D"(dst), "+S"(src), "+c"(words) : : "cc", "memory");
	__asm__ volatile ("rep movsb" : "+D"(dst), "+S"(src), "+c"(rest) : : "memory");
#else
	uint8_t* d = (uint8_t*)dst;
	const uint8_t* s = (const uint8_t*)src;
	while (n--) {
		*d++ = *s++;
	}
#endif
}

#endif
