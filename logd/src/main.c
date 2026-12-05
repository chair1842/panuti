/* SPDX-License-Identifier: BSD-3-Clause */

#include "logd.h"

#include <panuti/errno.h>
#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/seek.h>
#include <panuti/stat.h>
#include <panuti/syscall/syscallsf.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define COLOR_RED 4
#define COLOR_LIGHT_BROWN 14

#define CONSOLE_PATH "/dvc/console"
#define WAIT_CS 1000
#define RETRY_CS 100
#define OUTPUT_MAX (LOGD_RECORD_MAX + 64)

static int file_fd = -1;
static int pipe_fd = -1;

static char record[LOGD_RECORD_MAX];
static size_t record_len;
static bool record_over;

typedef struct {
	char* buf;
	size_t cap;
	size_t len;
} sink_t;

static void sink_putc(char c, void* arg) {
	sink_t* s = arg;
	if (s->len + 1 >= s->cap) {
		return;
	}

	s->buf[s->len++] = c;
	s->buf[s->len] = '\0';
}

static void sink_text(sink_t* s, const char* text, size_t len) {
	for (size_t i = 0; i < len; i++) {
		sink_putc(text[i], s);
	}
}

static void console_putc(char c, void* arg) {
	int fd = *(int*)arg;
	handle_write(fd, &c, 1);
}

static void console_text(int fd, const char* text) {
	while (*text) {
		console_putc(*text++, &fd);
	}
}

static void console_set_color(int fd, uint8_t attr) {
	console_putc('\033', &fd);
	console_putc('A', &fd);
	console_putc((char)attr, &fd);
}

static void console_reset(int fd) {
	console_putc('\033', &fd);
	console_putc('R', &fd);
}

static bool console_level_start(int fd, char level) {
	if (level == 'W') {
		console_set_color(fd, (uint8_t)COLOR_LIGHT_BROWN);
		return true;
	}

	if (level == 'E') {
		console_set_color(fd, (uint8_t)COLOR_RED);
		return true;
	}

	return false;
}

void logd_diag(char level, const char* fmt, ...) {
	int fd = handle_open(CONSOLE_PATH);
	if (fd < 0) {
		return;
	}

	if (!console_level_start(fd, level)) {
		handle_close(fd);
		return;
	}

	console_text(fd, "logd: ");

	va_list args;
	va_start(args, fmt);
	vfctprintf(console_putc, &fd, fmt, args);
	va_end(args);

	console_putc('\n', &fd);
	console_putc('\a', &fd);
	console_reset(fd);
	handle_close(fd);
}

static bool write_all(int fd, const char* data, size_t len) {
	while (len > 0) {
		int wrote = handle_write(fd, data, len);
		if (wrote <= 0) {
			return false;
		}

		data += wrote;
		len -= (size_t)wrote;
	}

	return true;
}

static void console_alert(int fd, char level, const char* data, size_t len) {
	if (!console_level_start(fd, level)) {
		return;
	}

	write_all(fd, data, len);
	console_putc('\a', &fd);
	console_reset(fd);
}

static bool ensure_dir(const char* path) {
	mkdir(path);

	dirent_entry_t st;
	return stat(path, &st) == 0 && st.type == INODE_DIR;
}

static bool setup_log(void) {
	if (!ensure_dir("/dkr/pda") || !ensure_dir("/dkr/pda/log")) {
		return false;
	}

	int rc = mkfile(LOGD_LOG_PATH);
	if (rc != 0 && rc != (int32_t)PANUTIERRNO_EXISTS) {
		return false;
	}

	int fd = handle_open(LOGD_LOG_PATH);
	if (fd < 0) {
		return false;
	}

	if (handle_seek(fd, 0, SEEK_END) != 0) {
		handle_close(fd);
		return false;
	}

	file_fd = fd;
	return true;
}

static void reset_pipe(void) {
	if (pipe_fd >= 0) {
		handle_close(pipe_fd);
		pipe_fd = -1;
	}

	panutisysf_unlink(LOGD_PIPE_PATH);
}

static bool setup_pipe(void) {
	if (!ensure_dir("/svc") || !ensure_dir("/svc/log")) {
		return false;
	}

	reset_pipe();

	int fd = panutisysf_mkpipe(LOGD_PIPE_PATH);
	if (fd < 0) {
		return false;
	}

	pipe_fd = fd;
	return true;
}

static bool is_space(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static char upper_char(char c) {
	if (c >= 'a' && c <= 'z') {
		return (char)(c - 'a' + 'A');
	}

	return c;
}

static void format_prefix(char* out, size_t cap, const logd_time_t* now) {
	sink_t sink = {out, cap, 0};
	out[0] = '\0';

	fctprintf(
		sink_putc,
		&sink,
		"[%04d-%02d-%02d %02d:%02d:%02d.%02d] ",
		now->year, now->month, now->day, now->hour, now->minute, now->second, now->centisecond
	);
}

static void emit_record(
	char level,
	const char* tag,
	size_t tag_len,
	const char* message,
	size_t message_len,
    const logd_time_t* now
) {
	char line[OUTPUT_MAX];
	sink_t sink = {line, sizeof(line), 0};
	line[0] = '\0';

	format_prefix(line, sizeof(line), now);
	sink.len = 0;
	while (line[sink.len] != '\0') {
		sink.len++;
	}

	sink_putc(level, &sink);
	sink_putc(' ', &sink);
	sink_text(&sink, tag, tag_len);
	sink_putc(' ', &sink);
	sink_text(&sink, message, message_len);
	sink_putc('\n', &sink);

	if (file_fd < 0 || !write_all(file_fd, line, sink.len)) {
		logd_diag('E', "could not write log file");
		file_fd = -1;
		return;
	}

	if (level == 'W' || level == 'E') {
		int fd = handle_open(CONSOLE_PATH);
		if (fd >= 0) {
			console_alert(fd, level, line, sink.len);
			handle_close(fd);
		}
	}
}

static void process_record(const char* record, size_t len, const logd_time_t* now) {
	while (len > 0 && is_space(record[len - 1])) {
		len--;
	}

	size_t i = 0;
	while (i < len && is_space(record[i])) {
		i++;
	}

	if (i >= len) {
		return;
	}

	char level = upper_char(record[i++]);
	if (level != 'D' && level != 'I' && level != 'W' && level != 'E') {
		return;
	}

	while (i < len && is_space(record[i])) {
		i++;
	}

	size_t tag_start = i;
	while (i < len && !is_space(record[i])) {
		i++;
	}

	size_t tag_len = i - tag_start;
	while (i < len && is_space(record[i])) {
		i++;
	}

	if (tag_len == 0 || i >= len) {
		return;
	}

	emit_record(level, record + tag_start, tag_len, record + i, len - i, now);
}



static void consume_bytes(const char* data, size_t len, const logd_time_t* now) {
	for (size_t i = 0; i < len; i++) {
		char c = data[i];

		if (record_over) {
			if (c == '\n') {
				record_over = false;
				record_len = 0;
				logd_diag('W', "dropped overlong record");
			}

			continue;
		}

		if (c == '\n') {
			process_record(record, record_len, now);
			record_len = 0;
			continue;
		}

		if (record_len + 1 >= sizeof(record)) {
			record_over = true;
			record_len = 0;
			continue;
		}

		record[record_len++] = c;
	}
}

static void drain_pipe(void) {
	logd_time_t now = {0};
	int64_t centis = 0;

	if (logd_clock_centis(&centis)) {
		logd_split_centis(centis, &now);
	} else {
		logd_diag('W', "clock unavailable");
	}

	char buf[512];

	for (;;) {
		uint32_t which = 0;
		int rc = hwait(&pipe_fd, 1, 0, &which);
		if (rc != 0) {
			return;
		}

		int n = handle_read(pipe_fd, buf, sizeof(buf));
		if (n < 0) {
			logd_diag('E', "pipe read failed");
			reset_pipe();
			return;
		}

		if (n == 0) {
			reset_pipe();
			return;
		}

		consume_bytes(buf, (size_t)n, &now);
	}
}

int main(void) {
	for (;;) {
		if (file_fd < 0) {
			setup_log();
		}

		if (pipe_fd < 0) {
			setup_pipe();
		}

		if (file_fd < 0 || pipe_fd < 0) {
			sleep(RETRY_CS);
			continue;
		}

		uint32_t which = 0;
		int rc = hwait(&pipe_fd, 1, WAIT_CS, &which);

		if (rc == 0) {
			drain_pipe();
		} else if (rc == (int)PANUTIERRNO_TIMEDOUT) {
			panutisysf_sync();
		} else {
			logd_diag('E', "wait failed: %d", rc);
			reset_pipe();
		}
	}

	return 0;
}
