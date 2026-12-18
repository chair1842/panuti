/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdlib.h>
#include <stdio.h>
#include "internal.h"

static FILE in0_file = {
	.fd = 0,
	.flags = STDIO_FLAG_READ | STDIO_FLAG_STREAM | STDIO_FLAG_STATIC | STDIO_FLAG_UNBUFFERED,
};

static FILE out0_file = {
	.fd = 0,
	.flags = STDIO_FLAG_WRITE | STDIO_FLAG_STREAM | STDIO_FLAG_STATIC | STDIO_FLAG_UNBUFFERED,
};

FILE* stdin = &in0_file;
FILE* stdout = &out0_file;
FILE* stderr = &out0_file;

static FILE** in_files;
static unsigned in_count;
static FILE** out_files;
static unsigned out_count;

static FILE* get_stream_file(FILE*** arr, unsigned* count, unsigned n, unsigned flags) {
	FILE** narr;
	FILE* f;

	if (n == 0) {
		return (flags & STDIO_FLAG_READ) ? &in0_file : &out0_file;
	}

	if (n < *count && (*arr)[n]) {
		return (*arr)[n];
	}

	if (n >= *count) {
		unsigned new_count;
		if (n == (unsigned)-1) {
			return NULL;
		}
		
		new_count = n + 1;
		narr = (FILE**)realloc(*arr, new_count * sizeof(FILE*));
		if (!narr) {
			return NULL;
		}
		
		while (*count < new_count) {
			narr[(*count)++] = NULL;
		}
		
		*arr = narr;
	}

	f = (FILE*)malloc(sizeof(FILE));
	if (!f) {
		return NULL;
	}
	
	f->fd = (int)n;
	f->flags = flags | STDIO_FLAG_STREAM | STDIO_FLAG_STATIC | STDIO_FLAG_UNBUFFERED;
	f->buf = NULL;
	f->cap = 0;
	f->pos = 0;
	f->len = 0;
	f->next = NULL;
	(*arr)[n] = f;
	return f;
}

FILE* instream(unsigned int n) {
	return get_stream_file(&in_files, &in_count, n, STDIO_FLAG_READ);
}

FILE* outstream(unsigned int n) {
	return get_stream_file(&out_files, &out_count, n, STDIO_FLAG_WRITE);
}
