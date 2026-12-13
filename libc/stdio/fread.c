/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdint.h>
#include <stdio.h>
#include "internal.h"

size_t fread(void* restrict data_out, size_t size, size_t nmemb, FILE* restrict stream) {
	if (!stream) {
		return 0;
	}

	if (!(stream->flags & STDIO_FLAG_READ)) {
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

	size_t total = size * nmemb;
	size_t done = 0;

	while (done < total) {
		int ret = stdio_read_bytes(stream, (char*)data_out + done, total - done);

		if (ret < 0) {
			stream->flags |= STDIO_FLAG_ERROR;
			break;
		}

		if (ret == 0) {
			stream->flags |= STDIO_FLAG_EOF;
			break;
		}

		done += (size_t)ret;
	}

	return done / size;
}
