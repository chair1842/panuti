/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_PKG_H
#define EMBR_PKG_H

#include <stddef.h>
#include <stdbool.h>

#define EMBR_PKG_MAX_LINES 256
#define EMBR_PKG_LINE_MAX 1024
#define EMBR_PKG_MAX_FILES 128

typedef enum embr_pkg_cmd_kind {
	EMBR_PKG_CMD_RUN,
	EMBR_PKG_CMD_MKDIR,
	EMBR_PKG_CMD_FILE
} embr_pkg_cmd_kind_t;

typedef struct embr_pkg_cmd {
	embr_pkg_cmd_kind_t kind;
	char arg1[EMBR_PKG_LINE_MAX];
	char arg2[EMBR_PKG_LINE_MAX];
} embr_pkg_cmd_t;

typedef struct embr_pkg_script {
	embr_pkg_cmd_t cmds[EMBR_PKG_MAX_LINES];
	size_t count;
} embr_pkg_script_t;

bool embr_pkg_parse(const char* data, size_t len, embr_pkg_script_t* out, const char* pkgpath);
bool embr_pkg_validate(const embr_pkg_script_t* script, const char* pkgpath);
bool embr_pkg_read(const char* pkgpath, embr_pkg_script_t* out);
bool embr_pkg_check_archive(const char* pkgpath, const embr_pkg_script_t* script);

#endif
