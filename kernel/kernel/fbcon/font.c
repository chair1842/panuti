/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/fbcon/font.h>
#include <stdint.h>
#include <limits.h>
#define _STDINT_H
#define _UINT64_T
#include <ssfn.h>
#include <kernel/fb/fb.h>
#include <kernel/klog.h>
#include <string.h>

extern const uint8_t _binary_fonts_Hack_sfn_start[];

// globals

static ssfn_t ctx;

static int cell_w;
static int cell_h;
static int cell_left;
static int cell_top;

static bool fb_abgr;

static int con_cols;
static int con_rows;

static int con_xoff;
static int con_yoff;

// the rest

static uint32_t fb_pack(uint8_t r, uint8_t g, uint8_t b) {
	return fb_pack_rgb(((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b);
}

static void utf8_encode(uint32_t cp, char out[5]) {
	int n = 0;
	
	if (cp < 0x80) {
		out[n++] = (char)cp;
	} else if (cp < 0x800) {
		out[n++] = (char)(0xC0 | (cp >> 6));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out[n++] = (char)(0xE0 | (cp >> 12));
		out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	} else {
		out[n++] = (char)(0xF0 | (cp >> 18));
		out[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
		out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		out[n++] = (char)(0x80 | (cp & 0x3F));
	}
	
	out[n] = 0;
}

int fbcon_font_init() {
	if (
		!kernel_fb.back ||
		kernel_fb.type != KERNEL_FB_TYPE_RGB ||
		kernel_fb.bpp != 32 ||
		kernel_fb.width > INT_MAX ||
		kernel_fb.height > INT_MAX ||
		kernel_fb.pitch > INT_MAX ||
		(kernel_fb.pitch & 3u) != 0 ||
		(uint64_t)kernel_fb.pitch < (uint64_t)kernel_fb.width * 4u
	) {
		return -1;
	}

	if (kernel_fb.red_size != 8 || kernel_fb.green_size != 8 ||
	    kernel_fb.blue_size != 8) {
		klog(KLOG_WARN, "fbcon: unsupported RGB channel widths\n");
		return -1;
	}

	if (kernel_fb.red_pos == 16 && kernel_fb.green_pos == 8 && kernel_fb.blue_pos == 0) {
		fb_abgr = false;
	} else if (kernel_fb.red_pos == 0 && kernel_fb.green_pos == 8 && kernel_fb.blue_pos == 16) {
		fb_abgr = true;
	} else {
		klog(KLOG_WARN, "fbcon: unsupported pixel layout\n");
		return -1;
	}

	int ret = ssfn_load(&ctx, _binary_fonts_Hack_sfn_start);
	if (ret != SSFN_OK) {
		klog(KLOG_WARN, "ssfn: load failed: %s\n", ssfn_error(ret));
		return ret;
	}

	ret = ssfn_select(&ctx, SSFN_FAMILY_ANY, NULL, SSFN_STYLE_REGULAR, 16);
	if (ret != SSFN_OK) {
		klog(KLOG_WARN, "ssfn: select failed: %s\n", ssfn_error(ret));
		return ret;
	}

	int w2;
	int h2;
	int l2;
	int t2;
	
	ssfn_bbox(&ctx, "M", &cell_w, &cell_h, &cell_left, &cell_top);
	ssfn_bbox(&ctx, "i", &w2, &h2, &l2, &t2);
	if (cell_w <= 0 || cell_h <= 0) {
		klog(KLOG_WARN, "fbcon: font returned invalid cell dimensions\n");
		return -1;
	}
	
	klog(
		KLOG_INFO,
		"ssfn: cell %dx%d left %d top %d ('i' width %d)\n",
		cell_w, cell_h, cell_left, cell_top, w2
	);

	con_cols = (int)kernel_fb.width / cell_w;
	con_rows = (int)kernel_fb.height / cell_h;
	
	int spare_x = (int)kernel_fb.width - con_cols * cell_w;
	int spare_y = (int)kernel_fb.height - con_rows * cell_h;

	con_xoff = spare_x / 2;
	con_yoff = spare_y / 2;

	return 0;
}

fbcon_metrics_t fbcon_font_getmetrics() {
	fbcon_metrics_t m = {
		.cell_w = cell_w,
		.cell_h = cell_h,
		.xoff = con_xoff,
		.yoff = con_yoff,
	};

	return m;
}

fbcon_size_t fbcon_font_getsize() {
	fbcon_size_t s = {0};

	s.cols = con_cols;
	s.rows = con_rows;

	return s;
}

int fbcon_font_putchar(int col, int row, uint32_t cp, uint32_t fg_rgb, uint32_t bg_rgb) {
	uint32_t px = con_xoff + ((uint32_t)col * (uint32_t)cell_w);
	uint32_t py = con_yoff + ((uint32_t)row * (uint32_t)cell_h);
	if (px + (uint32_t)cell_w > kernel_fb.width || py + (uint32_t)cell_h > kernel_fb.height) {
		return -1;
	}

	uint8_t* cell_ptr = kernel_fb.back + (size_t)py * kernel_fb.pitch + (size_t)px * 4;

	uint32_t bg = fb_pack((bg_rgb >> 16) & 0xFF, (bg_rgb >> 8) & 0xFF, bg_rgb & 0xFF);
	for (int y = 0; y < cell_h; y++) {
		uint32_t* line = (uint32_t*)(cell_ptr + (size_t)y * kernel_fb.pitch);
		for (int x = 0; x < cell_w; x++) {
			line[x] = bg;
		}
	}

	if (cp == ' ' || cp == 0) {
		return 0;
	}

	ssfn_buf_t buf = {
		.ptr = cell_ptr,
		.p = (int)kernel_fb.pitch,
		.w = fb_abgr ? -cell_w : cell_w,
		.h = cell_h,
		.fg = 0xFF000000u | fb_pack((fg_rgb >> 16) & 0xFF, (fg_rgb >> 8) & 0xFF, fg_rgb & 0xFF),
		.bg = 0xFF000000u | bg,
		.x = cell_left,
		.y = cell_top,
	};

	char s[5];
	utf8_encode(cp, s);
	int ret = ssfn_render(&ctx, &buf, s);
	return ret > 0 ? 0 : ret;
}