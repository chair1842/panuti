/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "install.h"
#include "info.h"
#include "instdb.h"
#include "pkg.h"
#include "tar.h"
#include <panuti/handle.h>
#include <stddef.h>
#include <stdio.h>

static const char* install_kind_name(embr_install_kind_t kind) {
	switch (kind) {
		case EMBR_INSTALL_FRESH:
			return "fresh install";
		case EMBR_INSTALL_UPGRADE:
			return "upgrade";
		case EMBR_INSTALL_REINSTALL:
			return "reinstall";
		case EMBR_INSTALL_DOWNGRADE:
			return "downgrade";
		default:
			return "install";
	}
}

static bool is_printable(unsigned char c) {
	return c >= 32 && c <= 126;
}

static void print_escaped(const char* s) {
	for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
		if (*p == '\\') {
			printf("\\\\");
		} else if (*p == '\n') {
			printf("\\n");
		} else if (*p == '\r') {
			printf("\\r");
		} else if (*p == '\t') {
			printf("\\t");
		} else if (is_printable(*p)) {
			putchar(*p);
		} else {
			printf("\\x%02x", (unsigned int)*p);
		}
	}
}

static bool confirm_run_commands(const embr_pkg_script_t* script) {
	size_t i;
	bool saw_file = false;
	size_t pre = 0;
	size_t post = 0;

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
			if (saw_file) {
				post++;
			} else {
				pre++;
			}
		} else if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
			saw_file = true;
		}
	}

	if (pre == 0 && post == 0) {
		return true;
	}

	printf("\nthis package contains run commands:\n");

	if (pre > 0) {
		printf("  pre-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			
			if (!saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}

	if (post > 0) {
		printf("  post-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			
			if (saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}

	printf("allow these commands to run? [y/N]: ");

	{
		char buf[16];
		int n = handle_read(0, buf, sizeof(buf) - 1);
		int first = (n > 0) ? (unsigned char)buf[0] : 'n';

		while (n > 0) {
			bool has_nl = false;
			int j;

			for (j = 0; j < n; j++) {
				if (buf[j] == '\n') {
					has_nl = true;
					break;
				}
			}

			if (has_nl) {
				break;
			}

			n = handle_read(0, buf, sizeof(buf) - 1);
		}

		if (first != 'y' && first != 'Y') {
			printf("embr: install aborted\n");
			return false;
		}
	}

	return true;
}

bool embr_cmd_install(const char* pkgpath, bool reinstall, bool downgrade) {
	embr_pkginfo_t info;
	embr_pkg_script_t script;
	embr_install_kind_t kind;
	size_t file_count = 0;
	size_t dir_count = 0;
	size_t i;

	if (!embr_ustar_info(pkgpath, &info)) {
		return false;
	}

	if (!embr_pkg_read(pkgpath, &script)) {
		return false;
	}

	if (!embr_pkg_check_archive(pkgpath, &script)) {
		return false;
	}

	if (!embr_db_check_state(info.name, info.pkgver, reinstall, downgrade, &kind)) {
		return false;
	}

	if (!embr_db_check_conflicts(info.name, &script)) {
		return false;
	}

	if (!embr_db_check_deps(info.requires)) {
		return false;
	}

	for (i = 0; i < script.count; i++) {
		if (script.cmds[i].kind == EMBR_PKG_CMD_FILE) {
			file_count++;
		} else if (script.cmds[i].kind == EMBR_PKG_CMD_MKDIR) {
			dir_count++;
		}
	}

	printf("\033[97m%s %s (pkgver %s)\033[0m\n", info.name, info.version, info.pkgver_str);
	printf("action: %s\n", install_kind_name(kind));
	printf("files: %zu, directories: %zu\n", file_count, dir_count);

	if (!confirm_run_commands(&script)) {
		return false;
	}

	printf("ok: %s %s (pkgver %s): %s\n", info.name, info.version, info.pkgver_str, install_kind_name(kind));
	return true;
}
