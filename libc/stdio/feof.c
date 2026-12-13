/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

int feof(FILE* stream) {
	if (!stream) {
		return 0;
	}

	return (stream->flags & STDIO_FLAG_EOF) ? 1 : 0;
}
