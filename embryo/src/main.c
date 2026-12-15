/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "info.h"
#include "tar.h"
#include <stdio.h>
#include <string.h>

static void usage(void) {
	printf("embryo - embr - the panuti package manager\n\n");
	printf("usage: embr <command> [args]\n\n");
	printf("commands:\n");
	printf("  info <package.embrpkg> - show package metadata\n");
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
	}

	printf("embr: unknown command '%s'\n", argv[1]);
	usage();
	return 1;
}
