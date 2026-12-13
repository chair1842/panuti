/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

int fputc(int c, FILE* stream) {
	if (!stream) {
		return EOF;
	}

	if (!(stream->flags & STDIO_FLAG_WRITE)) {
		stream->flags |= STDIO_FLAG_ERROR;
		return EOF;
	}

	char byte = (char)c;
	if (stdio_write_bytes(stream, &byte, 1) != 1) {
		stream->flags |= STDIO_FLAG_ERROR;
		return EOF;
	}

	return (unsigned char)c;
}
