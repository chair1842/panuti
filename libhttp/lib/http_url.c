/* SPDX-License-Identifier: BSD-3-Clause */

#include <string.h>
#include <strings.h>

#include <libhttp/http.h>

static bool http_url_host_char(char c) {
	if (c >= 'a' && c <= 'z') {
		return true;
	}
	
	if (c >= 'A' && c <= 'Z') {
		return true;
	}
	
	if (c >= '0' && c <= '9') {
		return true;
	}

	return c == '-' || c == '.' || c == '_';
}

static bool http_url_target_char(char c) {
	return c > ' ' && c != '\x7f';
}

int http_url_parse(const char* url, char* host, size_t host_len, int* port, char* path, size_t path_len) {
	if (!url || !host || !port || !path || host_len == 0 || path_len == 0) {
		return HTTP_ERR_ARG;
	}

	const char* p = url;

	if (strncasecmp(p, "http://", 7) == 0) {
		p += 7;
	} else if (strncasecmp(p, "https://", 8) == 0) {
		return HTTP_ERR_SCHEME;
	} else {
		return HTTP_ERR_URL;
	}

	if (!*p) {
		return HTTP_ERR_URL;
	}

	const char* authority_end = p;
	while (*authority_end && *authority_end != '/' && *authority_end != '?' && *authority_end != '#') {
		authority_end++;
	}

	const char* host_start = p;

	for (const char* q = p; q < authority_end; q++) {
		if (*q == '@') {
			host_start = q + 1;
		}
	}

	if (host_start >= authority_end || *host_start == '[') {
		return HTTP_ERR_URL;
	}

	const char* colon = NULL;

	for (const char* q = host_start; q < authority_end; q++) {
		if (*q == ':') {
			if (colon) {
				return HTTP_ERR_URL;
			}

			colon = q;
		}
	}

	const char* host_end = colon ? colon : authority_end;
	size_t host_size = (size_t)(host_end - host_start);

	if (host_size == 0 || host_size + 1 > host_len) {
		return HTTP_ERR_URL;
	}

	for (size_t i = 0; i < host_size; i++) {
		if (!http_url_host_char(host_start[i])) {
			return HTTP_ERR_URL;
		}
	}

	memcpy(host, host_start, host_size);
	host[host_size] = '\0';

	int port_value = HTTP_DEFAULT_PORT;

	if (colon) {
		const char* q = colon + 1;
		if (q == authority_end) {
			return HTTP_ERR_URL;
		}

		port_value = 0;

		while (q < authority_end) {
			if (*q < '0' || *q > '9') {
				return HTTP_ERR_URL;
			}

			port_value = port_value * 10 + (*q - '0');
			if (port_value > 65535) {
				return HTTP_ERR_URL;
			}

			q++;
		}

		if (port_value == 0) {
			return HTTP_ERR_URL;
		}
	}

	const char* target = authority_end;
	const char* url_end = target + strlen(target);
	const char* fragment = strchr(target, '#');
	if (fragment) {
		url_end = fragment;
	}

	bool add_slash = false;

	if (target == url_end || *target == '#') {
		target = "/";
		url_end = target + 1;
	} else if (*target == '?') {
		add_slash = true;
	}

	size_t target_size = (size_t)(url_end - target);

	for (size_t i = 0; i < target_size; i++) {
		if (!http_url_target_char(target[i])) {
			return HTTP_ERR_URL;
		}
	}

	if (target_size + (add_slash ? 1 : 0) + 1 > path_len) {
		return HTTP_ERR_URL;
	}

	size_t out = 0;

	if (add_slash) {
		path[out++] = '/';
	}

	memcpy(path + out, target, target_size);
	out += target_size;
	path[out] = '\0';

	*port = port_value;

	return HTTP_OK;
}

const char* http_status_text(int status) {
	switch (status) {
		case 100:
			return "Continue";
		case 101:
			return "Switching Protocols";
		case 200:
			return "OK";
		case 201:
			return "Created";
		case 202:
			return "Accepted";
		case 204:
			return "No Content";
		case 206:
			return "Partial Content";
		case 301:
			return "Moved Permanently";
		case 302:
			return "Found";
		case 303:
			return "See Other";
		case 304:
			return "Not Modified";
		case 307:
			return "Temporary Redirect";
		case 308:
			return "Permanent Redirect";
		case 400:
			return "Bad Request";
		case 401:
			return "Unauthorized";
		case 403:
			return "Forbidden";
		case 404:
			return "Not Found";
		case 405:
			return "Method Not Allowed";
		case 408:
			return "Request Timeout";
		case 409:
			return "Conflict";
		case 411:
			return "Length Required";
		case 413:
			return "Content Too Large";
		case 414:
			return "URI Too Long";
		case 418:
			return "I'm a teapot";
		case 429:
			return "Too Many Requests";
		case 500:
			return "Internal Server Error";
		case 501:
			return "Not Implemented";
		case 502:
			return "Bad Gateway";
		case 503:
			return "Service Unavailable";
		case 504:
			return "Gateway Timeout";
		default:
			return "Unknown";
	}
}

const char* http_strerror(int err) {
	switch (err) {
		case HTTP_OK: 
			return "success";
		case HTTP_ERR_ARG:
			return "invalid argument";
		case HTTP_ERR_URL:
			return "invalid URL";
		case HTTP_ERR_SCHEME:
			return "only http:// URLs are supported";
		case HTTP_ERR_RESOLVE:
			return "could not resolve host";
		case HTTP_ERR_CONNECT:
			return "could not connect";
		case HTTP_ERR_SEND:
			return "could not send request";
		case HTTP_ERR_RECV:
			return "could not receive response";
		case HTTP_ERR_PROTOCOL:
			return "malformed HTTP message";
		case HTTP_ERR_NOMEM:
			return "out of memory";
		case HTTP_ERR_TOO_LARGE:
			return "message is too large";
		case HTTP_ERR_BODY:
			return "invalid message body";
		case HTTP_ERR_LISTEN:
			return "could not accept a connection";
		default:
			return "unknown error";
	}
}
