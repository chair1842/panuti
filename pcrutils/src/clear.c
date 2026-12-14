/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <pcrutils/pcrutils.h>
#include <panuti/stream.h>

static const char HELP[] =
	"clear - a pcrutils utility\n\n"
	"clear sends the ANSI clear-screen sequence to the console\n\n"
	"args (only the first argument is considered):\n"
	"  -h - prints this help message\n";

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	static const char clear[] = "\033[0m\033[2J\033[H";
	size_t len = sizeof(clear) - 1;

	if (stream_write(0, clear, len) != (int)len) {
		printf("pcrutils: clear: write to out0 failed\n");
		return -1;
	}

	return 0;
}