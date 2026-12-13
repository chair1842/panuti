/* SPDX-License-Identifier: BSD-3-Clause */

#include <errno.h>
#include <panuti/handle.h>
#include <panuti/seek.h>
#include <panuti/syscall/syscallsf.h>
#include <stdint.h>
#include <stdio.h>
#include "internal.h"

FILE* fopen(const char* restrict path, const char* restrict mode) {
	if (!path || !mode) {
		errno = EINVAL;
		return nullptr;
	}

	unsigned flags;
	if (!stdio_mode_parse(mode, &flags)) {
		errno = EINVAL;
		return nullptr;
	}

	int fd = handle_open(path);
	if (fd < 0 && (flags & STDIO_FLAG_WRITE)) {
		panutisysf_mkfile(path);
		fd = handle_open(path);
	}

	if (fd < 0) {
		errno = stdio_errno(fd);
		return nullptr;
	}

	if (flags & STDIO_FLAG_TRUNC) {
		uint64_t zero = 0;
		panutisysf_resize(fd, &zero);
		handle_seek(fd, 0, SEEK_SET);
	} else if (flags & STDIO_FLAG_APPEND) {
		handle_seek(fd, 0, SEEK_END);
	}

	FILE* file = stdio_file_alloc(fd, flags | STDIO_FLAG_OWN);

	if (!file) {
		handle_close(fd);
		errno = ENOMEM;
		return nullptr;
	}

	return file;
}
