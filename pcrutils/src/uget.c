/* SPDX-License-Identifier: BSD-3-Clause */

#include <libhttp/http.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <pcrutils/pcrutils.h>

#define UGET_URL_MAX (HTTP_MAX_URL + 32)

static const char HELP[] =
	"uget - a pcrutils utility\n\n"
	"uget fetches a webpage from an http URL or a host and writes the response body to out0\n\n"
	"transport errors and non-2xx responses are reported and uget exits with an error\n\n"
	"usage:\n"
	"  uget [-p port] target\n\n"
	"args:\n"
	"  -p port - use this port, 80 by default; the target can also carry one, as in host:8080/path\n"
	"  -h - prints this help message\n\n"
	"examples:\n"
	"  uget 10.0.2.2\n"
	"  uget example.com/index.html\n"
	"  uget http://example.com:8080/\n"
	"  uget -p 8080 example.com/\n";

static bool uget_has_scheme(const char* target, const char* scheme) {
	size_t len = strlen(scheme);
	return strncasecmp(target, scheme, len) == 0;
}

static int uget_parse_port(const char* text, int* port_out) {
	bool ok;
	long value = pcr_parse_long(text, &ok);
	if (!ok || value < 1 || value > 65535) {
		return -1;
	}

	*port_out = (int)value;

	return 0;
}

static int uget_add_port(char* url, size_t cap, int port) {
	char* sep = strstr(url, "://");
	char* authority = sep ? sep + 3 : url;
	char* end = authority;

	while (*end && *end != '/' && *end != '?' && *end != '#') {
		end++;
	}

	char* host = authority;
	
	for (char* p = authority; p < end; p++) {
		if (*p == '@') {
			host = p + 1;
		}
	}

	for (char* p = host; p < end; p++) {
		if (*p == ':') {
			return -1;
		}
	}

	char digits[8];
	int digits_len = pcr_uformat((unsigned long)port, 10, digits);
	size_t pos = (size_t)(end - url);
	size_t extra = (size_t)digits_len + 1;
	size_t len = strlen(url);
	if (len + extra + 1 > cap) {
		return -1;
	}

	memmove(url + pos + extra, url + pos, len - pos + 1);
	url[pos] = ':';
	memcpy(url + pos + 1, digits, (size_t)digits_len);

	return 0;
}

static int uget_make_url(const char* target, int port, char* out, size_t cap) {
	if (!target || !*target || !out || cap == 0) {
		return -1;
	}

	if (uget_has_scheme(target, "http://") || uget_has_scheme(target, "https://")) {
		if (strlen(target) + 1 > cap) {
			return -1;
		}

		strcpy(out, target);
	} else {
		static const char prefix[] = "http://";
		size_t len = strlen(target);

		if (len + sizeof(prefix) > cap) {
			return -1;
		}

		memcpy(out, prefix, sizeof(prefix) - 1);
		memcpy(out + sizeof(prefix) - 1, target, len + 1);
	}

	if (port > 0) {
		return uget_add_port(out, cap, port);
	}

	return 0;
}

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	const char* target = NULL;
	int port = 0;

	for (int i = 1; i < argc; i++) {
		const char* arg = argv[i];

		if (strcmp(arg, "-p") == 0) {
			if (i + 1 >= argc) {
				printf("pcrutils: uget: -p needs a port\n");
				return -1;
			}

			if (uget_parse_port(argv[++i], &port) != 0) {
				printf("pcrutils: uget: '%s' is not a port\n", argv[i]);
				return -1;
			}

			continue;
		}

		if (arg[0] == '-' && arg[1] != '\0') {
			printf("pcrutils: uget: invalid option '%s'\n", arg);
			return -1;
		}

		if (target) {
			printf("pcrutils: uget: unexpected argument '%s'\n", arg);
			return -1;
		}

		target = arg;
	}

	if (!target) {
		printf("pcrutils: uget: missing target\n");
		return -1;
	}

	char url[UGET_URL_MAX];
	if (uget_make_url(target, port, url, sizeof(url)) != 0) {
		printf("pcrutils: uget: bad target '%s'\n", target);
		return -1;
	}

	http_client_response_t response;
	int rc = http_get(url, &response);
	if (rc != HTTP_OK) {
		printf("pcrutils: uget: %s: %s\n", url, http_strerror(rc));
		return -1;
	}

	if (response.status < 200 || response.status >= 300) {
		const char* reason = response.reason;

		if (!reason || !*reason) {
			reason = http_status_text(response.status);
		}

		printf("pcrutils: uget: %s: HTTP %d %s\n", url, response.status, reason);
		http_client_response_free(&response);
		return -1;
	}

	int written = pcr_write_all(0, response.body, response.body_len);

	http_client_response_free(&response);

	if (written != 0) {
		printf("pcrutils: uget: could not write to out0\n");
		return -1;
	}

	return 0;
}
