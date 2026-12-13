/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdarg.h>
#include <stdio.h>

#include "internal.h"
#include "printf.h"

int vfprintf(FILE* restrict stream, const char* restrict format, va_list arg) {
	if (!stream || !format) {
		return -1;
	}

	if (!(stream->flags & STDIO_FLAG_WRITE)) {
		stream->flags |= STDIO_FLAG_ERROR;
		return -1;
	}

	stdio_vfprintf_state_t state = { .file = stream };
	int ret = vfctprintf(stdio_vfprintf_emit, &state, format, arg);

	if (!state.failed && state.len) {
		if (stdio_write_all(stream, state.buf, state.len) < 0) {
			state.failed = true;
		}
	}

	if (state.failed) {
		stream->flags |= STDIO_FLAG_ERROR;
		return -1;
	}

	return ret;
}
