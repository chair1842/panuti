/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/seek.h>
#include <stdint.h>
#include <stdio.h>
#include "internal.h"

size_t fwrite(const void* restrict data, size_t size, size_t nmemb, FILE* restrict stream) {
	if (!stream) {
		return 0;
	}

	if (!(stream->flags & STDIO_FLAG_WRITE)) {
		stream->flags |= STDIO_FLAG_ERROR;
		return 0;
	}

	if (!size || !nmemb) {
		return 0;
	}

	if (nmemb > SIZE_MAX / size) {
		stream->flags |= STDIO_FLAG_ERROR;
		return 0;
	}

	if (stream->flags & STDIO_FLAG_APPEND) {
		stdio_seek(stream, 0, SEEK_END);
	}

	size_t total = size * nmemb;
	size_t done = 0;

	while (done < total) {
		int ret = stdio_write_bytes(stream, (const char*)data + done, total - done);

		if (ret <= 0) {
			stream->flags |= STDIO_FLAG_ERROR;
			break;
		}

		done += (size_t)ret;
	}

	return done / size;
}
