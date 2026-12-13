/* SPDX-License-Identifier: BSD-3-Clause */

#include <dnsd/dnsd.h>
#include <panuti/errno.h>
#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define REPLY_MAX 64
#define REPLY_WAIT_CS 2000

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

static bool is_dotted_quad(const char* s) {
	for (int part = 0; part < 4; part++) {
		int value = 0;
		int digits = 0;

		while (*s >= '0' && *s <= '9' && digits < 4) {
			value = value * 10 + (*s++ - '0');
			digits++;
		}

		if (digits == 0 || digits > 3 || value > 255) {
			return false;
		}

		if (part < 3 && *s++ != '.') {
			return false;
		}
	}

	return *s == '\0';
}

static bool name_is_sendable(const char* name) {
	size_t len = strlen(name);
	if (len == 0 || len > DNSD_NAME_MAX) {
		return false;
	}

	for (size_t i = 0; i < len; i++) {
		if (name[i] <= ' ' || name[i] > '~') {
			return false;
		}
	}

	return true;
}

static bool read_reply(int fd, char* out, size_t cap) {
	size_t len = 0;

	while (len + 1 < cap) {
		uint32_t which = 0;
		if (hwait(&fd, 1, REPLY_WAIT_CS, &which) != 0) {
			return false;
		}

		int n = handle_read(fd, out + len, cap - 1 - len);
		if (n <= 0) {
			return false;
		}

		len += (size_t)n;

		if (out[len - 1] == '\n') {
			out[len - 1] = '\0';
			return true;
		}
	}

	return false;
}

static int parse_reply(const char* reply, char ip_out[DNSD_IP_MAX]) {
	if (strncmp(reply, "OK ", 3) == 0 && is_dotted_quad(reply + 3)) {
		strcpy(ip_out, reply + 3);
		return DNSD_OK;
	}

	if (strcmp(reply, "ERR badname") == 0) {
		return DNSD_ERR_BADNAME;
	}

	if (strcmp(reply, "ERR nxdomain") == 0) {
		return DNSD_ERR_NXDOMAIN;
	}

	if (strcmp(reply, "ERR timeout") == 0) {
		return DNSD_ERR_TIMEOUT;
	}

	if (strcmp(reply, "ERR noserver") == 0) {
		return DNSD_ERR_NOSERVER;
	}

	return DNSD_ERR_SERVFAIL;
}

int dnsd_resolve(const char* name, char ip_out[DNSD_IP_MAX]) {
	if (!name || !ip_out) {
		return DNSD_ERR_BADNAME;
	}

	if (is_dotted_quad(name)) {
		strcpy(ip_out, name);
		return DNSD_OK;
	}

	if (!name_is_sendable(name)) {
		return DNSD_ERR_BADNAME;
	}

	unsigned pid = (unsigned)panutisysf_getpid();

	char path[48] = "";
	sink_t path_sink = {path, sizeof(path), 0};
	fctprintf(sink_putc, &path_sink, "%s/%u", DNSD_REPLY_DIR, pid);

	panutisysf_unlink(path);

	int reply_fd = panutisysf_mkpipe(path);
	if (reply_fd < 0) {
		return DNSD_ERR_UNAVAILABLE;
	}

	char request[DNSD_NAME_MAX + 16] = "";
	sink_t sink = {request, sizeof(request), 0};
	fctprintf(sink_putc, &sink, "%u %s\n", pid, name);

	int rc = DNSD_ERR_UNAVAILABLE;
	int in_fd = handle_open(DNSD_PIPE_PATH);

	if (in_fd >= 0) {
		if (handle_write(in_fd, request, sink.len) == (int)sink.len) {
			char reply[REPLY_MAX];
			rc = read_reply(reply_fd, reply, sizeof(reply)) ? parse_reply(reply, ip_out) : DNSD_ERR_TIMEOUT;
		}

		handle_close(in_fd);
	}

	handle_close(reply_fd);
	panutisysf_unlink(path);

	return rc;
}

const char* dnsd_strerror(int err) {
	switch (err) {
	case DNSD_OK:
		return "success";
	case DNSD_ERR_BADNAME:
		return "bad host name";
	case DNSD_ERR_NXDOMAIN:
		return "no such host";
	case DNSD_ERR_SERVFAIL:
		return "name server failure";
	case DNSD_ERR_TIMEOUT:
		return "lookup timed out";
	case DNSD_ERR_NOSERVER:
		return "no name server configured";
	case DNSD_ERR_UNAVAILABLE:
		return "dnsd is not running";
	default:
		return "unknown error";
	}
}
