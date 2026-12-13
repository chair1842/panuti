/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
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

	FILE* file = fopen("/tty/0/tty", "r+");
	if (!file) {
		printf("pcrutils: clear: could not open /tty/0/tty\n");
		return -1;
	}

	static const char clear[] = "\033[0m\033[2J\033[H";
	size_t len = sizeof(clear) - 1;
	int failed = fwrite(clear, 1, len, file) != len;

	if (fclose(file) != 0) {
		failed = 1;
	}

	if (failed) {
		printf("pcrutils: clear: write to the tty failed\n");
		return -1;
	}

	return 0;
}