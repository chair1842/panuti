/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdarg.h>
#include <stdio.h>
#include "printf.h"

int sprintf(char* restrict out, const char* restrict format, ...) {
	va_list args;
	va_start(args, format);
	int ret = vsprintf_(out, format, args);
	va_end(args);
	return ret;
}
