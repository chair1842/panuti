/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_TAR_H
#define EMBR_TAR_H

#include "info.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define EMBR_PATH_MAX 256

typedef struct embr_tar_entry{
	char name[EMBR_PATH_MAX];
	unsigned long long size;
	char typeflag;
} embr_tar_entry_t;

typedef bool (*embr_tar_walk_cb)(const embr_tar_entry_t* entry, void* ctx, const char* pkgpath);

bool embr_ustar_info(const char* pkgpath, embr_pkginfo_t* out);
bool embr_ustar_read_file(const char* pkgpath, const char* wanted, char** out_buf, size_t* out_size);
bool embr_ustar_walk(const char* pkgpath, embr_tar_walk_cb cb, void* ctx);
const char* embr_tar_normalize_name(const char* name);

#endif
