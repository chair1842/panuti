/* SPDX-License-Identifier: BSD-3-Clause */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <panuti/stream.h>
#include <pcrutils/pcrutils.h>

static bool broadcast = true;
static bool last_newline = true;
static bool had_output = false;

static const char HELP[] =
	"in - a pcrutils utility\n\n"
	"in reads a file's contents and outputs them to all out streams\n"
	"in differs from cat in that it doesn't concatenate, it takes one file\n\n"
	"usage:\n"
	"  in [path] [args]\n\n"
	"args go after the path\n\n"
	"args:\n"
	"  -h - prints this help message\n"
	"  -o - only output to out0\n";

static int out_file(int no_streams, const char* path) {
	FILE* file = fopen(path, "r");
	if (!file) {
		if (errno == ENOENT) {
			printf("pcrutils: in: %s: no such file\n", path);
		} else {
			printf("pcrutils: in: %s: could not open the file\n", path);
		}

		return -1;
	}

	int failed = 0;

	char buf[128];
	for (;;) {
		size_t n = fread(buf, 1, sizeof(buf), file);
		if (ferror(file)) {
			printf("pcrutils: in: %s: could not read the file\n", path);
			failed = 1;
			break;
		}

		if (n == 0) {
			break;
		}

		if (pcr_output(no_streams, buf, n, !broadcast) != 0) {
			printf("pcrutils: in: %s: could not write to the out streams\n", path);
			failed = 1;
			break;
		}

		last_newline = buf[n - 1] == '\n';
		had_output = true;
	}

	fclose(file);

	if (failed == 0 && had_output && !last_newline) {
		if (pcr_output(no_streams, "\n", 1, !broadcast) != 0) {
			return -1;
		}
	}

	return failed ? -1 : 0;
}

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	if (argc < 2) {
		printf("pcrutils: in: no file given\n");
		return -1;
	}

	for (int i = 2; i < argc; i++) {
		const char* a = argv[i];

		if (a[0] != '-' || a[1] == '\0') {
			printf("pcrutils: in: unexpected argument '%s'\n", a);
			return -1;
		}

		if (strcmp(a, "-o") != 0) {
			printf("pcrutils: in: invalid option '%s'\n", a + 1);
			return -1;
		}

		broadcast = false;
	}

	nstreams_t counts = nstream();

	int no_streams = counts.out;
	if (no_streams <= 0) {
		printf("pcrutils: in: there are no out streams to write to\n");
		return -1;
	}

	return out_file(no_streams, argv[1]);
}
