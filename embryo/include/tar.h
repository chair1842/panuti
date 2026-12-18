/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_TAR_H
#define EMBR_TAR_H

#include "info.h"
#include <stddef.h>
#include <stdio.h>
#include "pkg.h"

#define EMBR_PATH_MAX 256

typedef struct embr_tar_entry{
	char name[EMBR_PATH_MAX];
	unsigned long long size;
	char typeflag;
} embr_tar_entry_t;

typedef bool (*embr_tar_walk_cb)(const embr_tar_entry_t* entry, void* ctx, const char* pkgpath);

typedef struct {
	char name[EMBR_PKG_LINE_MAX];
	unsigned long long data_offset;
	unsigned long long size;
	bool found;
} embr_tar_file_ref_t;

bool embr_ustar_info(const char* pkgpath, embr_pkginfo_t* out);
bool embr_ustar_read_file(const char* pkgpath, const char* wanted, char** out_buf, size_t* out_size);
bool embr_ustar_extract_file_to_fd(const char* pkgpath, const char* wanted, int outfd);
bool embr_ustar_extract_to_path(const char* pkgpath, const char* wanted, const char* dest_tmp_path);
bool embr_ustar_walk(const char* pkgpath, embr_tar_walk_cb cb, void* ctx);
bool embr_ustar_load_meta(
	const char* pkgpath,
	embr_pkginfo_t* info_out,
	char** info_buf, size_t* info_size,
	char** pkg_buf, size_t* pkg_size
);

bool embr_ustar_load_install_meta(
	const char* pkgpath,
	embr_pkginfo_t* info_out,
	char** info_buf, size_t* info_size,
	char** pkg_buf, size_t* pkg_size,
	const embr_pkg_script_t* script
);

bool embr_ustar_index_files(const char* pkgpath, embr_tar_file_ref_t* refs, size_t nrefs);
bool embr_ustar_extract_indexed_to_path(const char* pkgpath, const embr_tar_file_ref_t* ref, const char* dest_tmp_path);
const char* embr_tar_normalize_name(const char* name);

#endif
