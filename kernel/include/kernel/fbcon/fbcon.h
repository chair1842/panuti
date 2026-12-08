/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_FBCON_H
#define _KERNEL_FBCON_H

#include <stddef.h>
#include <stdint.h>
#include <kernel/txmcon.h>

void fbcon_initialize(void);
void fbcon_putchar(char c);
void fbcon_write(const char* data, size_t size);
void fbcon_writestring(const char* data);
void fbcon_scroll(void);
void fbcon_fsetcolor(enum ansi_color fg_color, enum ansi_color bg_color);
void fbcon_clear(void);
void fbcon_flip(void);
void fbcon_release(void);

#endif
