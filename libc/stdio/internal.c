/* SPDX-License-Identifier: BSD-3-Clause */

#include <errno.h>
#include <panuti/errno.h>
#include <panuti/handle.h>
#include <panuti/seek.h>
#include <panuti/stream.h>
#include <panuti/syscall/syscallsf.h>
#include <stdlib.h>
#include <string.h>
#include "internal.h"

static FILE* stdio_files;

int stdio_errno(int err) {
	switch ((int32_t)err) {
		case PANUTIERRNO_NOTFOUND:
			return ENOENT;
		case PANUTIERRNO_EXISTS:
			return EEXIST;
		case PANUTIERRNO_NOMEM:
			return ENOMEM;
		case PANUTIERRNO_BADFD:
			return EBADF;
		case PANUTIERRNO_NOFDS:
			return EMFILE;
		case PANUTIERRNO_BUSY:
			return EBUSY;
		case PANUTIERRNO_INVALIDARG:
		case PANUTIERRNO_INVALIDADDR:
			return EINVAL;
		default:
			return EIO;
	}
}

static int stdio_raw_read(FILE* file, void* data_out, size_t len) {
	if (file->flags & STDIO_FLAG_STREAM) {
		return stream_read(file->fd, data_out, len);
	}

	return handle_read(file->fd, data_out, len);
}

static int stdio_raw_write(FILE* file, const void* data, size_t len) {
	if (file->flags & STDIO_FLAG_STREAM) {
		return stream_write(file->fd, data, len);
	}

	return handle_write(file->fd, data, len);
}

static int stdio_raw_seek(FILE* file, off_t offset, int whence) {
	if (file->flags & STDIO_FLAG_STREAM) {
		return -1;
	}

	return handle_seek(file->fd, offset, whence);
}

static int stdio_ensure_buffer(FILE* file) {
	if (file->cap || (file->flags & STDIO_FLAG_UNBUFFERED)) {
		return 0;
	}

	unsigned char* buffer = malloc(BUFSIZ);
	if (!buffer) {
		file->flags |= STDIO_FLAG_UNBUFFERED;
		return 0;
	}

	file->buf = buffer;
	file->cap = BUFSIZ;
	file->flags |= STDIO_FLAG_BUF_OWNED;

	return 0;
}

bool stdio_mode_parse(const char* mode, unsigned* flags) {
	if (!mode || !*mode || !flags) {
		return false;
	}

	unsigned parsed;

	switch (*mode++) {
		case 'r':
			parsed = STDIO_FLAG_READ;
			break;
		case 'w':
			parsed = STDIO_FLAG_WRITE | STDIO_FLAG_TRUNC;
			break;
		case 'a':
			parsed = STDIO_FLAG_WRITE | STDIO_FLAG_APPEND;
			break;
		default:
			return false;
	}

	bool plus = false;

	while (*mode) {
		if (*mode == '+') {
			if (plus) {
				return false;
			}

			plus = true;
		} else if (*mode != 'b') {
			return false;
		}

		mode++;
	}

	if (plus) {
		parsed |= STDIO_FLAG_READ | STDIO_FLAG_WRITE;
	}

	*flags = parsed;
	return true;
}

FILE* stdio_file_alloc(int fd, unsigned flags) {
	FILE* file = malloc(sizeof(*file));

	if (!file) {
		return nullptr;
	}

	file->fd = fd;
	file->flags = flags;
	file->buf = nullptr;
	file->cap = 0;
	file->pos = 0;
	file->len = 0;
	file->next = stdio_files;
	stdio_files = file;

	return file;
}

void stdio_unregister(FILE* file) {
	FILE** link = &stdio_files;

	while (*link) {
		if (*link == file) {
			*link = file->next;
			return;
		}

		link = &(*link)->next;
	}
}

int stdio_flush(FILE* file) {
	if (!file || (file->flags & STDIO_FLAG_READING) || file->pos == 0) {
		return 0;
	}

	size_t done = 0;
	while (done < file->pos) {
		int ret = stdio_raw_write(file, file->buf + done, file->pos - done);

		if (ret <= 0) {
			file->flags |= STDIO_FLAG_ERROR;
			return -1;
		}

		done += (size_t)ret;
	}

	file->pos = 0;
	return 0;
}

int stdio_flush_all(void) {
	int result = 0;

	for (FILE* file = stdio_files; file; file = file->next) {
		if (stdio_flush(file) < 0) {
			result = -1;
		}
	}

	return result;
}

int stdio_sync(FILE* file) {
	if (!file || stdio_flush(file) < 0) {
		return -1;
	}

	if (!(file->flags & STDIO_FLAG_READING)) {
		return 0;
	}

	size_t unread = file->len - file->pos;

	if (unread) {
		if (stdio_raw_seek(file, -(off_t)unread, SEEK_CUR) < 0) {
			file->flags |= STDIO_FLAG_ERROR;
			return -1;
		}
	}

	file->pos = 0;
	file->len = 0;
	file->flags &= ~STDIO_FLAG_READING;

	return 0;
}

static int stdio_prepare_read(FILE* file) {
	if (!file) {
		return -1;
	}

	if (file->flags & STDIO_FLAG_READING) {
		return 0;
	}

	if (stdio_flush(file) < 0) {
		return -1;
	}

	stdio_ensure_buffer(file);

	file->pos = 0;
	file->len = 0;
	file->flags |= STDIO_FLAG_READING;

	return 0;
}

static int stdio_prepare_write(FILE* file) {
	if (!file) {
		return -1;
	}

	if ((file->flags & STDIO_FLAG_READING) && stdio_sync(file) < 0) {
		return -1;
	}

	return stdio_ensure_buffer(file);
}

int stdio_read_bytes(FILE* file, void* data_out, size_t len) {
	if (stdio_prepare_read(file) < 0) {
		return -1;
	}

	if (len == 0) {
		return 0;
	}

	if (file->cap == 0) {
		return stdio_raw_read(file, data_out, len);
	}

	if (file->pos < file->len) {
		size_t available = file->len - file->pos;
		size_t take = available < len ? available : len;
		memcpy(data_out, file->buf + file->pos, take);
		file->pos += take;
		return (int)take;
	}

	if (len >= file->cap) {
		return stdio_raw_read(file, data_out, len);
	}

	int ret = stdio_raw_read(file, file->buf, file->cap);
	if (ret <= 0) {
		return ret;
	}

	file->pos = 0;
	file->len = (size_t)ret;

	size_t take = file->len < len ? file->len : len;
	memcpy(data_out, file->buf, take);
	file->pos += take;
	return (int)take;
}

int stdio_write_bytes(FILE* file, const void* data, size_t len) {
	if (stdio_prepare_write(file) < 0) {
		return -1;
	}

	if (len == 0) {
		return 0;
	}

	if (file->cap == 0) {
		return stdio_raw_write(file, data, len);
	}

	if (len >= file->cap) {
		if (stdio_flush(file) < 0) {
			return -1;
		}

		return stdio_raw_write(file, data, len);
	}

	if (file->pos + len > file->cap && stdio_flush(file) < 0) {
		return -1;
	}

	memcpy(file->buf + file->pos, data, len);
	file->pos += len;

	return (int)len;
}

int stdio_write_all(FILE* file, const void* data, size_t len) {
	const char* bytes = data;
	size_t done = 0;

	while (done < len) {
		int ret = stdio_write_bytes(file, bytes + done, len - done);

		if (ret <= 0) {
			return -1;
		}

		done += (size_t)ret;
	}

	return 0;
}

int stdio_seek(FILE* file, off_t offset, int whence) {
	if (!file || (file->flags & STDIO_FLAG_STREAM)) {
		return -1;
	}

	if (stdio_sync(file) < 0) {
		return -1;
	}

	return stdio_raw_seek(file, offset, whence);
}

off_t stdio_tell(FILE* file) {
	if (!file || (file->flags & STDIO_FLAG_STREAM)) {
		return -1;
	}

	int64_t offset = 0;

	if (panutisysf_seek(file->fd, &offset, SEEK_CUR) < 0) {
		return -1;
	}

	if (file->flags & STDIO_FLAG_READING) {
		offset -= (int64_t)(file->len - file->pos);
	} else {
		offset += (int64_t)file->pos;
	}

	if (offset < 0) {
		return -1;
	}

	return (off_t)offset;
}

void stdio_vfprintf_emit(char c, void* arg) {
	stdio_vfprintf_state_t* state = arg;

	if (state->failed) {
		return;
	}

	state->buf[state->len++] = c;

	if (state->len == sizeof(state->buf)) {
		if (stdio_write_all(state->file, state->buf, state->len) < 0) {
			state->failed = true;
		}

		state->len = 0;
	}
}
