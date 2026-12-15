/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_TAR_H
#define EMBR_TAR_H

#include "info.h"
#include <stddef.h>

#define EMBR_PATH_MAX 256

typedef struct {
	char name[EMBR_PATH_MAX];
	unsigned long long size;
	char typeflag;
} embr_tar_entry_t;

bool embr_ustar_info(const char* pkgpath, embr_pkginfo_t* out);

#endif
