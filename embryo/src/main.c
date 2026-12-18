/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "info.h"
#include "pkg.h"
#include "tar.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "install.h"
#include "instdb.h"

static void usage(void) {
	printf("embryo - embr - the panuti package manager\n\n");
	printf("usage: embr <command> [args]\n\n");
	printf("commands:\n");
	printf("  info <package.embrpkg> - show package metadata\n");
	printf("  verify <package.embrpkg> - verify package metadata and script\n");
	printf("  install [-r <root>] [--reinstall] [--downgrade] <package.embrpkg> - install a package\n");
	printf("  list [-r <root>] - list installed packages\n");
}

static bool cmd_info(const char* pkgpath) {
	embr_pkginfo_t* info = (embr_pkginfo_t*)malloc(sizeof(*info));
	bool ok = false;

	if (!info) {
		printf("embr: out of memory\n");
		return false;
	}

	if (!embr_ustar_info(pkgpath, info)) {
		goto out;
	}

	printf("\033[97m%s\033[0m\n", info->name);
	if (info->description[0] != '\0') {
		printf("%s\n\n", info->description);
	} else {
		printf("\n");
	}
	
	if (info->version[0] != '\0') {
		printf("version: %s (pkgver %s)\n", info->version, info->pkgver_str);
	} else {
		printf("version: %s\n", info->pkgver_str);
	}
	
	if (info->author[0] != '\0') {
		printf("author: %s\n", info->author);
	}
	
	if (info->license[0] != '\0') {
		printf("license: %s\n", info->license);
	}
	
	if (info->homepage[0] != '\0') {
		printf("website: %s\n\n", info->homepage);
	}
	
	if (info->requires[0] != '\0') {
		printf("\ndepends on: %s\n", info->requires);
	}

	ok = true;

out:
	free(info);
	return ok;
}

static bool cmd_verify(const char* pkgpath) {
	embr_pkginfo_t* info = (embr_pkginfo_t*)malloc(sizeof(*info));
	embr_pkg_script_t* script = (embr_pkg_script_t*)malloc(sizeof(*script));
	bool ok = false;

	if (!info || !script) {
		printf("embr: out of memory\n");
		goto out;
	}

	if (!embr_ustar_info(pkgpath, info)) {
		goto out;
	}

	if (!embr_pkg_read(pkgpath, script)) {
		goto out;
	}

	if (!embr_pkg_check_archive(pkgpath, script)) {
		goto out;
	}

	if (info->version[0] != '\0') {
		printf("ok: %s %s (pkgver %s)\n", info->name, info->version, info->pkgver_str);
	} else {
		printf("ok: %s %s\n", info->name, info->pkgver_str);
	}
	ok = true;

out:
	free(info);
	free(script);
	return ok;
}

static bool cmd_install(const char* pkgpath, const char* root, bool reinstall, bool downgrade) {
	return embr_cmd_install(pkgpath, root, reinstall, downgrade);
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
		const char* root = EMBR_DEFAULT_ROOT;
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

			if (strcmp(argv[i], "-r") == 0) {
				if (i + 1 >= argc) {
					printf("embr: install: -r expects a root path\n");
					return 1;
				}
				
				root = argv[++i];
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
			printf("usage: embr install [-r <root>] [--reinstall] [--downgrade] <package.embrpkg>\n");
			return 1;
		}

		return cmd_install(pkgpath, root, reinstall, downgrade) ? 0 : 1;
	} else if (strcmp(argv[1], "list") == 0) {
		const char* root = EMBR_DEFAULT_ROOT;
		char dbdir[512];
		int i;

		for (i = 2; i < argc; i++) {
			if (strcmp(argv[i], "-r") == 0) {
				if (i + 1 >= argc) {
					printf("embr: list: -r expects a root path\n");
					return 1;
				}
				
				root = argv[++i];
				continue;
			}

			printf("embr: list: unknown option '%s'\n", argv[i]);
			return 1;
		}

		if (!embr_db_dir_for_root(root, dbdir, sizeof(dbdir))) {
			printf("embr: root path is too long\n");
			return 1;
		}

		return embr_db_list(dbdir) ? 0 : 1;
	}

	printf("embr: unknown command '%s'\n", argv[1]);
	usage();
	return 1;
}
