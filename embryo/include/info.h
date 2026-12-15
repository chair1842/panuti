/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_INFO_H
#define EMBR_INFO_H

#include <stddef.h>

#define EMBR_INFO_MAX 65536
#define EMBR_FIELD_MAX 512

typedef struct embr_pkginfo {
	char name[EMBR_FIELD_MAX];
	char version[EMBR_FIELD_MAX];
	char pkgver_str[EMBR_FIELD_MAX];
	long pkgver;
	int pkgver_set;
	char description[EMBR_FIELD_MAX];
	char author[EMBR_FIELD_MAX];
	char license[EMBR_FIELD_MAX];
	char homepage[EMBR_FIELD_MAX];
	char requires[EMBR_FIELD_MAX];
} embr_pkginfo_t;

void embr_pkginfo_init(embr_pkginfo_t* info);
bool embr_pkginfo_parse(const char* data, size_t len, embr_pkginfo_t* out, const char* pkgpath);
bool embr_pkginfo_validate(const embr_pkginfo_t* info, const char* pkgpath);

#endif
