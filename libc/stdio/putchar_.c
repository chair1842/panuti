/* SPDX-License-Identifier: BSD-3-Clause */

#include "printf.h"
#include <stdio.h>

void putchar_(char c) {
	fputc(c, stdout);
}
