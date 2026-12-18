/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>

#if defined(__is_libk)
#include <kernel/fbcon/fbcon.h>
#else
#endif

int putchar(int ic) {
#if defined(__is_libk)
	char c = (char)ic;
	fbcon_write(&c, sizeof(c));
	return ic;
#else
	return fputc(ic, stdout);
#endif
}
