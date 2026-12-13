/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

int fflush(FILE* stream) {
	if (!stream) {
		return stdio_flush_all();
	}

	return stdio_flush(stream);
}
