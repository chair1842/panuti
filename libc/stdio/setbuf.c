/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <stdlib.h>
#include "internal.h"

void setbuf(FILE* restrict stream, char* restrict buf) {
	if (!stream) {
		return;
	}

	stdio_sync(stream);

	if (stream->flags & STDIO_FLAG_BUF_OWNED) {
		free(stream->buf);
	}

	stream->buf = (unsigned char*)buf;
	stream->cap = buf ? BUFSIZ : 0;
	stream->pos = 0;
	stream->len = 0;
	stream->flags &= ~(STDIO_FLAG_BUF_OWNED | STDIO_FLAG_READING);

	if (buf) {
		stream->flags &= ~STDIO_FLAG_UNBUFFERED;
	} else {
		stream->flags |= STDIO_FLAG_UNBUFFERED;
	}
}
