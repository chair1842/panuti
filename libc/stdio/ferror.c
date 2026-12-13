/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

int ferror(FILE* stream) {
	if (!stream) {
		return 0;
	}

	return (stream->flags & STDIO_FLAG_ERROR) ? 1 : 0;
}
