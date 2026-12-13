/* SPDX-License-Identifier: BSD-3-Clause */

#include "dns.h"
#include <dnsd/dnsd.h>
#include <logd/logd.h>
#include <panuti/errno.h>
#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/stat.h>
#include <panuti/syscall/syscallsf.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RESOLV_PATH "/dkr/pda/dnsd_resv"
#define NET_DNS_PATH "/net/en0/dns"

#define RETRY_CS 100
#define ATTEMPTS 3
#define ATTEMPT_CS 200
#define STRAY_MAX 8

#define CACHE_SIZE 32
#define CACHE_TTL_MAX 3600

#define REQUEST_MAX (DNSD_NAME_MAX + 16)

typedef struct {
	char name[DNSD_NAME_MAX + 1];
	char ip[DNSD_IP_MAX];
	int64_t expires_cs;
} cache_entry_t;

typedef struct {
	char* buf;
	size_t cap;
	size_t len;
} sink_t;

static cache_entry_t cache[CACHE_SIZE];
static size_t cache_next;

static int pipe_fd = -1;

static char request[REQUEST_MAX];
static size_t request_len;
static bool request_over;

static void sink_putc(char c, void* arg) {
	sink_t* s = arg;
	if (s->len + 1 >= s->cap) {
		return;
	}

	s->buf[s->len++] = c;
	s->buf[s->len] = '\0';
}

static size_t format(char* out, size_t cap, const char* fmt, ...) {
	sink_t sink = {out, cap, 0};
	out[0] = '\0';

	va_list args;
	va_start(args, fmt);
	vfctprintf(sink_putc, &sink, fmt, args);
	va_end(args);

	return sink.len;
}

static void log_line(char level, const char* fmt, ...) {
	int fd = logd_open();
	if (fd < 0) {
		return;
	}

	va_list args;
	va_start(args, fmt);
	logd_vwritef(fd, level, "dnsd", fmt, args);
	va_end(args);

	logd_close(fd);
}

static int read_file(const char* path, char* out, size_t cap) {
	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	int n = handle_read(fd, out, cap - 1);
	handle_close(fd);

	if (n < 0) {
		return -1;
	}

	out[n] = '\0';
	return n;
}

static int64_t uptime_cs(void) {
	char buf[32];
	if (read_file("/dvc/time/uptime", buf, sizeof(buf)) <= 0) {
		return 0;
	}

	int64_t centis = 0;
	for (const char* p = buf; *p >= '0' && *p <= '9'; p++) {
		centis = centis * 10 + (*p - '0');
	}

	return centis;
}

static bool copy_address(const char* s, char out[DNSD_IP_MAX]) {
	size_t n = 0;

	while ((*s >= '0' && *s <= '9') || *s == '.') {
		if (n + 1 >= DNSD_IP_MAX) {
			return false;
		}

		out[n++] = *s++;
	}

	out[n] = '\0';
	return n > 0 && strcmp(out, "0.0.0.0") != 0;
}

static bool find_server(char out[DNSD_IP_MAX]) {
	char buf[512];

	if (read_file(RESOLV_PATH, buf, sizeof(buf)) > 0) {
		const char* line = buf;

		while (line) {
			if (strncmp(line, "nameserver ", 11) == 0) {
				const char* value = line + 11;
				while (*value == ' ') {
					value++;
				}

				if (copy_address(value, out)) {
					return true;
				}
			}

			line = strchr(line, '\n');
			if (line) {
				line++;
			}
		}
	}

	return read_file(NET_DNS_PATH, buf, sizeof(buf)) > 0 && copy_address(buf, out);
}

static const char* cache_find(const char* name, int64_t now) {
	for (size_t i = 0; i < CACHE_SIZE; i++) {
		if (cache[i].expires_cs > now && strcmp(cache[i].name, name) == 0) {
			return cache[i].ip;
		}
	}

	return nullptr;
}

static void cache_put(const char* name, const char* ip, uint32_t ttl, int64_t now) {
	if (ttl == 0) {
		return;
	}

	if (ttl > CACHE_TTL_MAX) {
		ttl = CACHE_TTL_MAX;
	}

	cache_entry_t* e = &cache[cache_next];
	cache_next = (cache_next + 1) % CACHE_SIZE;

	strcpy(e->name, name);
	strcpy(e->ip, ip);
	e->expires_cs = now + (int64_t)ttl * 100;
}

static int udp_open(const char* server) {
	int clone = handle_open("/net/udp/clone");
	if (clone < 0) {
		return -1;
	}

	char number[8];
	int n = handle_read(clone, number, sizeof(number) - 1);
	int data = -1;

	if (n > 0) {
		number[n] = '\0';

		char path[32];
		format(path, sizeof(path), "/net/udp/%s/connect", number);

		char target[32];
		size_t target_len = format(target, sizeof(target), "%s 53\n", server);

		int connect = handle_open(path);
		if (connect >= 0) {
			bool ok = handle_write(connect, target, target_len) == (int)target_len;
			handle_close(connect);

			if (ok) {
				format(path, sizeof(path), "/net/udp/%s/data", number);
				data = handle_open(path);
			}
		}
	}

	handle_close(clone);

	return data;
}

static uint16_t query_id(void) {
	static uint16_t counter;
	uint16_t id = 0;

	int fd = handle_open("/dvc/random");
	if (fd >= 0) {
		if (handle_read(fd, &id, sizeof(id)) != sizeof(id)) {
			id = 0;
		}

		handle_close(fd);
	}

	return (uint16_t)(id ^ ++counter);
}

static int lookup(const char* name, char ip_out[DNSD_IP_MAX], uint32_t* ttl_out) {
	uint8_t query[DNS_PACKET_MAX];
	uint8_t reply[DNS_PACKET_MAX];

	size_t query_len = dns_build_query(query, sizeof(query), query_id(), name);
	if (query_len == 0) {
		return DNSD_ERR_BADNAME;
	}

	char server[DNSD_IP_MAX];
	if (!find_server(server)) {
		return DNSD_ERR_NOSERVER;
	}

	int fd = udp_open(server);
	if (fd < 0) {
		return DNSD_ERR_SERVFAIL;
	}

	int rc = DNSD_ERR_TIMEOUT;

	for (int attempt = 0; attempt < ATTEMPTS && rc == DNSD_ERR_TIMEOUT; attempt++) {
		if (handle_write(fd, query, query_len) != (int)query_len) {
			rc = DNSD_ERR_SERVFAIL;
			break;
		}

		for (int stray = 0; stray < STRAY_MAX; stray++) {
			uint32_t which = 0;
			if (hwait(&fd, 1, ATTEMPT_CS, &which) != 0) {
				break;
			}

			int n = handle_read(fd, reply, sizeof(reply));
			if (n < 0) {
				rc = DNSD_ERR_SERVFAIL;
				break;
			}

			uint8_t ip[4];
			dns_reply_t result = dns_parse_reply(reply, (size_t)n, query, query_len, ip, ttl_out);

			if (result == DNS_REPLY_IGNORE) {
				continue;
			}

			if (result == DNS_REPLY_OK) {
				format(ip_out, DNSD_IP_MAX, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
				rc = DNSD_OK;
			} else {
				rc = result == DNS_REPLY_NXDOMAIN ? DNSD_ERR_NXDOMAIN : DNSD_ERR_SERVFAIL;
			}

			break;
		}
	}

	handle_close(fd);

	return rc;
}

static const char* error_word(int err) {
	switch (err) {
		case DNSD_ERR_BADNAME:
			return "badname";
		case DNSD_ERR_NXDOMAIN:
			return "nxdomain";
		case DNSD_ERR_TIMEOUT:
			return "timeout";
		case DNSD_ERR_NOSERVER:
			return "noserver";
		default:
			return "servfail";
	}
}

static void send_reply(unsigned pid, const char* text, size_t len) {
	char path[48];
	format(path, sizeof(path), "%s/%u", DNSD_REPLY_DIR, pid);

	int fd = handle_open(path);
	if (fd < 0) {
		return;
	}

	handle_write(fd, text, len);
	handle_close(fd);
}

static void handle_request(char* line) {
	unsigned pid = 0;
	char* p = line;

	while (*p >= '0' && *p <= '9') {
		pid = pid * 10 + (unsigned)(*p++ - '0');
	}

	if (p == line || *p++ != ' ') {
		return;
	}

	char* name = p;
	size_t len = strlen(name);

	for (size_t i = 0; i < len; i++) {
		if (name[i] >= 'A' && name[i] <= 'Z') {
			name[i] = (char)(name[i] - 'A' + 'a');
		}
	}

	char ip[DNSD_IP_MAX];
	int rc = DNSD_OK;
	int64_t now = uptime_cs();
	const char* cached = len <= DNSD_NAME_MAX ? cache_find(name, now) : nullptr;

	if (len > DNSD_NAME_MAX) {
		rc = DNSD_ERR_BADNAME;
	} else if (cached) {
		strcpy(ip, cached);
	} else {
		uint32_t ttl = 0;
		rc = lookup(name, ip, &ttl);

		if (rc == DNSD_OK) {
			cache_put(name, ip, ttl, now);
		} else if (rc != DNSD_ERR_NXDOMAIN && rc != DNSD_ERR_BADNAME) {
			log_line(LOGD_LEVEL_WARN, "lookup of %s failed: %s", name, error_word(rc));
		}
	}

	char reply[64];

	// heh, what a format
	size_t reply_len = rc == DNSD_OK
		? format(reply, sizeof(reply), "OK %s\n", ip)
		: format(reply, sizeof(reply), "ERR %s\n", error_word(rc));

	send_reply(pid, reply, reply_len);
}

static void consume_bytes(const char* data, size_t len) {
	for (size_t i = 0; i < len; i++) {
		char c = data[i];

		if (c == '\n') {
			if (!request_over) {
				request[request_len] = '\0';
				handle_request(request);
			}

			request_len = 0;
			request_over = false;
			continue;
		}

		if (request_len + 1 >= sizeof(request)) {
			request_over = true;
			continue;
		}

		request[request_len++] = c;
	}
}

static bool ensure_dir(const char* path) {
	mkdir(path);

	dirent_entry_t st;
	return stat(path, &st) == 0 && st.type == INODE_DIR;
}

static bool setup_pipe(void) {
	if (!ensure_dir("/svc") || !ensure_dir("/svc/dns") || !ensure_dir(DNSD_REPLY_DIR)) {
		return false;
	}

	panutisysf_unlink(DNSD_PIPE_PATH);

	int fd = panutisysf_mkpipe(DNSD_PIPE_PATH);
	if (fd < 0) {
		return false;
	}

	pipe_fd = fd;
	return true;
}

static void reset_pipe(void) {
	handle_close(pipe_fd);
	pipe_fd = -1;
	panutisysf_unlink(DNSD_PIPE_PATH);
}

int main(void) {
	for (;;) {
		if (pipe_fd < 0 && !setup_pipe()) {
			sleep(RETRY_CS);
			continue;
		}

		char buf[512];
		int n = handle_read(pipe_fd, buf, sizeof(buf));

		if (n <= 0) {
			log_line(LOGD_LEVEL_ERROR, "pipe read failed");
			reset_pipe();
			sleep(RETRY_CS);
			continue;
		}

		consume_bytes(buf, (size_t)n);
	}

	return 0;
}
