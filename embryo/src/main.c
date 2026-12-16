/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "info.h"
#include "pkg.h"
#include "tar.h"
#include <stdio.h>
#include <string.h>
#include "instdb.h"

static void usage(void) {
	printf("embryo - embr - the panuti package manager\n\n");
	printf("usage: embr <command> [args]\n\n");
	printf("commands:\n");
	printf("  info <package.embrpkg> - show package metadata\n");
	printf("  verify <package.embrpkg> - verify package metadata and script\n");
	printf("  install [--reinstall] [--downgrade] <package.embrpkg> - validate package for install (for now)\n");
}

static bool cmd_info(const char* pkgpath) {
	embr_pkginfo_t info;

	if (!embr_ustar_info(pkgpath, &info)) {
		return false;
	}

	printf("\033[97m%s\033[0m\n", info.name);
	printf("%s\n\n", info.description);
	printf("version: %s (pkgver %s)\n", info.version, info.pkgver_str);
	printf("author: %s\n", info.author);
	printf("license: %s\n", info.license);
	printf("website: %s\n\n", info.homepage);
	printf("depends on: %s\n", info.requires);

	return true;
}

static bool cmd_verify(const char* pkgpath) {
	embr_pkginfo_t info;
	embr_pkg_script_t script;

	if (!embr_ustar_info(pkgpath, &info)) {
		return false;
	}

	if (!embr_pkg_read(pkgpath, &script)) {
		return false;
	}

	if (!embr_pkg_check_archive(pkgpath, &script)) {
		return false;
	}

	printf("ok: %s %s (pkgver %s)\n", info.name, info.version, info.pkgver_str);
	return true;
}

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

static bool cmd_install(const char* pkgpath, bool reinstall, bool downgrade) {
	embr_pkginfo_t info;
	embr_pkg_script_t script;
	embr_install_kind_t kind;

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

	printf("ok: %s %s (pkgver %s): %s\n", info.name, info.version, info.pkgver_str, install_kind_name(kind));
	return true;
}

int main(int argc, char** argv) {
	if (argc < 2) {
		usage();
		return 1;
	}

	if (strcmp(argv[1], "-h") == 0) {
		usage();
		return 0;
	}

	if (strcmp(argv[1], "info") == 0) {
		if (argc != 3) {
			printf("embr: info: expected a package path\n");
			printf("usage: embr info <package.embrpkg>\n");
			return 1;
		}

		return cmd_info(argv[2]) ? 0 : 1;
	} else if (strcmp(argv[1], "verify") == 0) {
		if (argc != 3) {
			printf("embr: verify: expected a package path\n");
			printf("usage: embr verify <package.embrpkg>\n");
			return 1;
		}

		return cmd_verify(argv[2]) ? 0 : 1;
	} else if (strcmp(argv[1], "install") == 0) {
		bool reinstall = false;
		bool downgrade = false;
		const char* pkgpath = NULL;
		int i;

		for (i = 2; i < argc; i++) {
			if (strcmp(argv[i], "--reinstall") == 0) {
				reinstall = true;
				continue;
			}

			if (strcmp(argv[i], "--downgrade") == 0) {
				downgrade = true;
				continue;
			}

			if (argv[i][0] == '-') {
				printf("embr: install: unknown option '%s'\n", argv[i]);
				return 1;
			}

			if (pkgpath) {
				printf("embr: install: too many arguments\n");
				return 1;
			}

			pkgpath = argv[i];
		}

		if (!pkgpath) {
			printf("embr: install: expected a package path\n");
			printf("usage: embr install [--reinstall] [--downgrade] <package.embrpkg>\n");
			return 1;
		}

		return cmd_install(pkgpath, reinstall, downgrade) ? 0 : 1;
	}

	printf("embr: unknown command '%s'\n", argv[1]);
	usage();
	return 1;
}
