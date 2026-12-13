/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/seek.h>
#include <stdio.h>
#include "internal.h"

FILE* fdopen(int fd, const char* mode) {
	if (fd < 0 || !mode) {
		return nullptr;
	}

	unsigned flags;
	if (!stdio_mode_parse(mode, &flags)) {
		return nullptr;
	}

	FILE* file = stdio_file_alloc(fd, flags | STDIO_FLAG_OWN);
	if (!file) {
		return nullptr;
	}

	if (flags & STDIO_FLAG_APPEND) {
		stdio_seek(file, 0, SEEK_END);
	}

	return file;
}
