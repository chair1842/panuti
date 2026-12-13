/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

void clearerr(FILE* stream) {
	if (!stream) {
		return;
	}

	stream->flags &= ~(STDIO_FLAG_EOF | STDIO_FLAG_ERROR);
}
