/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <sys/types.h>
#include "internal.h"

long ftell(FILE* stream) {
	off_t offset = stdio_tell(stream);

	if (offset < 0) {
		return -1;
	}

	return (long)offset;
}
