/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <pintctl.h>

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static const char USAGE[] =
	"pintctl - control the panuti init system\n\n"
	"usage:\n"
	"  pintctl start <target>\n"
	"  pintctl stop <target>\n"
	"  pintctl restart <service>\n"
	"  pintctl reload\n";

int main(int argc, char** argv) {
	if (argc < 2) {
		printf("%s", USAGE);
		return -1;
	}

	const char* cmd = argv[1];
	if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "help") == 0) {
		printf("%s", USAGE);
		return 0;
	}

	if (strcmp(cmd, "reload") == 0) {
		if (argc != 2) {
			printf("%s", USAGE);
			return -1;
		}
		
		if (pintctl_reload() != 0) {
			printf("pintctl: reload failed\n");
			return -1;
		}
		
		return 0;
	}

	bool takes_target = strcmp(cmd, "start") == 0 || strcmp(cmd, "stop") == 0 || strcmp(cmd, "restart") == 0;
	if (!takes_target || argc != 3) {
		printf("%s", USAGE);
		return -1;
	}

	int rc;
	if (strcmp(cmd, "start") == 0) {
		rc = pintctl_start(argv[2]);
	} else if (strcmp(cmd, "stop") == 0) {
		rc = pintctl_stop(argv[2]);
	} else {
		rc = pintctl_restart(argv[2]);
	}

	if (rc != 0) {
		printf("pintctl: %s %s failed\n", cmd, argv[2]);
		return -1;
	}

	return 0;
}
