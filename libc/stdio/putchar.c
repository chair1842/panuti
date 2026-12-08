/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>

#if defined(__is_libk)
#else
#include <panuti/syscall/syscallsf.h>
#endif

int putchar(int ic) {
#if defined(__is_libk)
#else
	char c = (char)ic;
	panutisysf_stream_write(0, &c, sizeof(c));
#endif
	return ic;
}
