/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <sys/types.h>
#include "internal.h"

int fseek(FILE* stream, long offset, int whence) {
	if (!stream || stdio_seek(stream, (off_t)offset, whence) < 0) {
		return -1;
	}

	stream->flags &= ~STDIO_FLAG_EOF;

	return 0;
}
