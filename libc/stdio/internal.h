/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _STDIO_INTERNAL_H
#define _STDIO_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#define STDIO_FLAG_READ (1u << 0)
#define STDIO_FLAG_WRITE (1u << 1)
#define STDIO_FLAG_APPEND (1u << 2)
#define STDIO_FLAG_TRUNC (1u << 3)
#define STDIO_FLAG_EOF (1u << 4)
#define STDIO_FLAG_ERROR (1u << 5)
#define STDIO_FLAG_OWN (1u << 6)
#define STDIO_FLAG_STREAM (1u << 7)
#define STDIO_FLAG_STATIC (1u << 8)
#define STDIO_FLAG_UNBUFFERED (1u << 9)
#define STDIO_FLAG_BUF_OWNED (1u << 10)
#define STDIO_FLAG_READING (1u << 11)

struct FILE {
	int fd;
	unsigned flags;
	unsigned char* buf;
	size_t cap;
	size_t pos;
	size_t len;
	struct FILE* next;
};

typedef struct {
	FILE* file;
	char buf[128];
	size_t len;
	bool failed;
} stdio_vfprintf_state_t;

bool stdio_mode_parse(const char* mode, unsigned* flags);
int stdio_errno(int err);
FILE* stdio_file_alloc(int fd, unsigned flags);
void stdio_unregister(FILE* file);
int stdio_flush(FILE* file);
int stdio_flush_all(void);
int stdio_sync(FILE* file);
int stdio_read_bytes(FILE* file, void* data_out, size_t len);
int stdio_write_bytes(FILE* file, const void* data, size_t len);
int stdio_write_all(FILE* file, const void* data, size_t len);
int stdio_seek(FILE* file, off_t offset, int whence);
off_t stdio_tell(FILE* file);
void stdio_vfprintf_emit(char c, void* arg);

#endif
