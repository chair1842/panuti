/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <panuti/handle.h>
#include <pcrutils/pcrutils.h>

static const char HELP[] =
	"pwerop - a pcrutils utility\n\n"
	"pwerop either reboots or shuts down the system if specified.\n"
	"if not specified, pwerop does nothing\n"
	"if many operations are specified (why), the order of precedence is this:\n"
	"  reboot, shutdown"
	"args:\n"
	"  -h - prints this help message\n"
	"  -s - specify shutdown\n"
	"  -r - specify reboot\n";

static int activate_point(const char* path) {
	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	int rc = activate(fd);
	handle_close(fd);
	return rc == 0 ? 0 : -1;
}

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	if (pcr_option_provided(argc, argv, "r")) {
		if (activate_point("/svc/restart")) {
			printf("pcrutils: pwerop: reboot failed\n");
			return -1;
		}
		
		return 0;
	} else if (pcr_option_provided(argc, argv, "s")) {
		if (activate_point("/svc/shutdown")) {
			printf("pcrutils: pwerop: shutdown failed\n");
			return -1;
		}
		
		return 0;
	}

	printf("pcrutils: pwerop: you no specify, i no do\n");
	return 0;
}