/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_FBCON_FONT_H
#define _KERNEL_FBCON_FONT_H

#include <stdint.h>

typedef struct fbcon_size {
	int cols;
	int rows;
} fbcon_size_t;

int fbcon_font_init();
fbcon_size_t fbcon_font_getsize();
int fbcon_font_putchar(int col, int row, uint32_t cp, uint32_t fb_rgb, uint32_t bg_rgb);

#endif