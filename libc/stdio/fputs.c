/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <string.h>
#include "internal.h"

int fputs(const char* restrict text, FILE* restrict stream) {
	if (!stream || !text) {
		return EOF;
	}

	if (!(stream->flags & STDIO_FLAG_WRITE)) {
		stream->flags |= STDIO_FLAG_ERROR;
		return EOF;
	}

	if (stdio_write_all(stream, text, strlen(text)) < 0) {
		stream->flags |= STDIO_FLAG_ERROR;
		return EOF;
	}

	return 0;
}
