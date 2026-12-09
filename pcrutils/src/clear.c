/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <panuti/handle.h>
#include <panuti/errno.h>
#include <pcrutils/pcrutils.h>

static const char HELP[] =
	"clear - a pcrutils utility\n\n"
	"clear sends the ANSI clear-screen sequence to the console\n\n"
	"args (only the first argument is considered):\n"
	"  -h - prints this help message\n";

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	int fd = handle_open("/tty/0/tty");
	if (fd < 0) {
		printf("pcrutils: clear: could not open /tty/0/tty\n");
		return -1;
	}

	static const char clear[] = "\033[0m\033[2J\033[H";
	int r = handle_write(fd, clear, sizeof(clear) - 1);
	handle_close(fd);

	if (r <= 0) {
		printf("pcrutils: clear: write to the tty failed\n");
		return -1;
	}

	return 0;
}