/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINT_H
#define PINT_H

#include <stddef.h>

typedef struct target {
	char* name;

	char** requires;
	size_t require_count;

	char** wants;
	size_t want_count;
} target_t;

#endif