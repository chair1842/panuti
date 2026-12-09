/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_FBCON_H
#define _KERNEL_FBCON_H

#include <stddef.h>
#include <stdint.h>

typedef enum ansi_color : uint8_t {
	ANSI_COLOR_BLACK = 0,
	ANSI_COLOR_BLUE = 1,
	ANSI_COLOR_GREEN = 2,
	ANSI_COLOR_CYAN = 3,
	ANSI_COLOR_RED = 4,
	ANSI_COLOR_MAGENTA = 5,
	ANSI_COLOR_BROWN = 6,
	ANSI_COLOR_LIGHT_GREY = 7,
	ANSI_COLOR_DARK_GREY = 8,
	ANSI_COLOR_LIGHT_BLUE = 9,
	ANSI_COLOR_LIGHT_GREEN = 10,
	ANSI_COLOR_LIGHT_CYAN = 11,
	ANSI_COLOR_LIGHT_RED = 12,
	ANSI_COLOR_LIGHT_MAGENTA = 13,
	ANSI_COLOR_LIGHT_BROWN = 14,
	ANSI_COLOR_WHITE = 15,
} ansi_color_t;

void fbcon_initialize(void);
void fbcon_putchar(char c);
void fbcon_write(const char* data, size_t size);
void fbcon_writestring(const char* data);
void fbcon_fsetcolor(enum ansi_color fg_color, enum ansi_color bg_color);
void fbcon_flip(void);
void fbcon_release(void);
int fbcon_get_rows(void);
int fbcon_get_cols(void);

#endif
