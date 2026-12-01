/* SPDX-License-Identifier: BSD-3-Clause */

#include <logd/logd.h>

#include <panuti/handle.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct {
	char* buf;
	size_t cap;
	size_t len;
	bool full;
} fmt_sink_t;

static void fmt_putc(char c, void* arg) {
	fmt_sink_t* sink = arg;

	if (sink->len + 1 >= sink->cap) {
		sink->full = true;
		return;
	}

	sink->buf[sink->len++] = c;
}

static int write_all(int fd, const char* data, size_t len) {
	while (len > 0) {
		int wrote = handle_write(fd, data, len);
		if (wrote <= 0) {
			return -1;
		}

		data += wrote;
		len -= (size_t)wrote;
	}

	return 0;
}

static bool is_space(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static char normalize_level(char level) {
	switch (level) {
	case 'd':
		return 'D';
	case 'i':
		return 'I';
	case 'w':
		return 'W';
	case 'e':
		return 'E';
	default:
		return level;
	}
}

int logd_open(void) {
	return handle_open(LOGD_PIPE_PATH);
}

int logd_close(int fd) {
	return handle_close(fd);
}

int logd_write(int fd, char level, const char* tag, const char* message) {
	if (fd < 0 || !tag || !message) {
		return -1;
	}

	level = normalize_level(level);
	if (level != LOGD_LEVEL_DEBUG && level != LOGD_LEVEL_INFO &&
		level != LOGD_LEVEL_WARN && level != LOGD_LEVEL_ERROR) {
		return -1;
	}

	size_t tag_len = 0;
	while (tag[tag_len] && !is_space(tag[tag_len])) {
		tag_len++;
	}

	if (tag_len == 0 || tag[tag_len] != '\0') {
		return -1;
	}

	size_t message_len = 0;
	while (message[message_len]) {
		if (message[message_len] == '\n') {
			return -1;
		}

		message_len++;
	}

	if (tag_len + message_len > LOGD_RECORD_MAX - 5) {
		return -1;
	}

	char record[LOGD_RECORD_MAX];
	size_t len = 0;

	record[len++] = level;
	record[len++] = ' ';
	memcpy(record + len, tag, tag_len);
	len += tag_len;
	record[len++] = ' ';
	memcpy(record + len, message, message_len);
	len += message_len;
	record[len++] = '\n';

	return write_all(fd, record, len);
}

int logd_vwritef(int fd, char level, const char* tag, const char* fmt, va_list args) {
	if (!fmt) {
		return -1;
	}

	char message[LOGD_RECORD_MAX];
	fmt_sink_t sink = {message, sizeof(message), 0, false};
	message[0] = '\0';

	vfctprintf(fmt_putc, &sink, fmt, args);
	if (sink.full) {
		return -1;
	}

	message[sink.len] = '\0';
	return logd_write(fd, level, tag, message);
}

int logd_writef(int fd, char level, const char* tag, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int rc = logd_vwritef(fd, level, tag, fmt, args);
	va_end(args);
	return rc;
}

int logd_debug(int fd, const char* tag, const char* message) {
	return logd_write(fd, LOGD_LEVEL_DEBUG, tag, message);
}

int logd_info(int fd, const char* tag, const char* message) {
	return logd_write(fd, LOGD_LEVEL_INFO, tag, message);
}

int logd_warn(int fd, const char* tag, const char* message) {
	return logd_write(fd, LOGD_LEVEL_WARN, tag, message);
}

int logd_error(int fd, const char* tag, const char* message) {
	return logd_write(fd, LOGD_LEVEL_ERROR, tag, message);
}

int logd_debugf(int fd, const char* tag, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int rc = logd_vwritef(fd, LOGD_LEVEL_DEBUG, tag, fmt, args);
	va_end(args);
	return rc;
}

int logd_infof(int fd, const char* tag, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int rc = logd_vwritef(fd, LOGD_LEVEL_INFO, tag, fmt, args);
	va_end(args);
	return rc;
}

int logd_warnf(int fd, const char* tag, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int rc = logd_vwritef(fd, LOGD_LEVEL_WARN, tag, fmt, args);
	va_end(args);
	return rc;
}

int logd_errorf(int fd, const char* tag, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int rc = logd_vwritef(fd, LOGD_LEVEL_ERROR, tag, fmt, args);
	va_end(args);
	return rc;
}
