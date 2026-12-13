/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include <stdio.h>
#include <stdlib.h>
#include "internal.h"

int fclose(FILE* stream) {
	if (!stream) {
		return EOF;
	}

	int status = stdio_flush(stream);

	if (stream->flags & STDIO_FLAG_STATIC) {
		return status < 0 ? EOF : 0;
	}

	stdio_unregister(stream);

	if ((stream->flags & STDIO_FLAG_OWN) && !(stream->flags & STDIO_FLAG_STREAM)) {
		if (handle_close(stream->fd) < 0) {
			status = -1;
		}
	}

	if (stream->flags & STDIO_FLAG_BUF_OWNED) {
		free(stream->buf);
	}

	free(stream);

	return status < 0 ? EOF : 0;
}
