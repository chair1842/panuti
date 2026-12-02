/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef PINSTALL_COPY_H
#define PINSTALL_COPY_H

#include <stddef.h>

typedef void (*copy_status_fn)(const char* path, size_t size, void* user);

int recursive_copy(const char* src, const char* dst);
int recursive_copy_ex(const char* src, const char* dst, copy_status_fn on_file, void* user);

#endif
