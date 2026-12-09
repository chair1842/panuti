/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_KPANIC_FB_H
#define _KERNEL_KPANIC_FB_H

#include <stdarg.h>
#include <stdint.h>

int kpanic_fb_begin(uint32_t fg, uint32_t bg);
void kpanic_fb_color(uint32_t fg, uint32_t bg);
void kpanic_fb_out(char c, void* arg);
void kpanic_fb_nl(void);
int kpanic_fb_printf(const char* fmt, ...);
int kpanic_fb_vprintf(const char* fmt, va_list args);

#endif
