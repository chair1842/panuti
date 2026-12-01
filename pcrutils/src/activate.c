/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <stdint.h>

#include <panuti/errno.h>
#include <panuti/handle.h>
#include <pcrutils/pcrutils.h>

static const char HELP[] =
	"activate - a pcrutils utility\n\n"
	"activate fires one or more event points\n\n"
	"args:\n"
	"  -h - prints this help message\n"
	"  <path> - point to activate; more than one path may be given\n";

static int activate_one(const char* path) {
	int fd = handle_open(path);
	if (fd < 0) {
		printf("pcrutils: activate: %s: could not open\n", path);
		return -1;
	}

	int rc = activate(fd);
	handle_close(fd);

	if ((uint32_t)rc == PANUTIERRNO_UNSUPPORTEDOP) {
		printf("pcrutils: activate: %s: not an activatable point\n", path);
		return -1;
	}

	if (rc != 0) {
		printf("pcrutils: activate: %s: could not activate\n", path);
		return -1;
	}

	return 0;
}

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	if (argc < 2) {
		printf("pcrutils: activate: missing point path\n");
		return -1;
	}

	int status = 0;

	for (int i = 1; i < argc; i++) {
		if (activate_one(argv[i]) != 0) {
			status = -1;
		}
	}

	return status;
}
