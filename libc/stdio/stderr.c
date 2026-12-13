/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include "internal.h"

static FILE stderr_file = {
	.fd = 0,
	.flags = STDIO_FLAG_WRITE | STDIO_FLAG_STREAM | STDIO_FLAG_STATIC | STDIO_FLAG_UNBUFFERED,
};

FILE* stderr = &stderr_file;
