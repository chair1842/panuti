/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "http_internal.h"

static bool http_is_space(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool http_buf_reserve(http_buf_t* buf, size_t extra) {
	if (!buf) {
		return false;
	}

	if (extra > SIZE_MAX - buf->len) {
		return false;
	}

	size_t need = buf->len + extra;
	if (need <= buf->cap) {
		return true;
	}

	size_t cap = buf->cap ? buf->cap : 64;
	while (cap < need) {
		if (cap > SIZE_MAX / 2) {
			cap = need;
			break;
		}

		cap *= 2;
	}

	char* data = realloc(buf->data, cap);
	if (!data) {
		return false;
	}

	buf->data = data;
	buf->cap = cap;

	return true;
}

void http_buf_init(http_buf_t* buf) {
	if (buf) {
		buf->data = NULL;
		buf->len = 0;
		buf->cap = 0;
	}
}

void http_buf_free(http_buf_t* buf) {
	if (!buf) {
		return;
	}

	free(buf->data);
	buf->data = NULL;
	buf->len = 0;
	buf->cap = 0;
}

bool http_buf_append(http_buf_t* buf, const void* data, size_t len) {
	if (!buf || (!data && len > 0)) {
		return false;
	}

	if (!http_buf_reserve(buf, len)) {
		return false;
	}

	if (len > 0) {
		memcpy(buf->data + buf->len, data, len);
		buf->len += len;
	}

	return true;
}

bool http_buf_puts(http_buf_t* buf, const char* text) {
	if (!text) {
		return false;
	}

	return http_buf_append(buf, text, strlen(text));
}

bool http_buf_putc(http_buf_t* buf, char c) {
	return http_buf_append(buf, &c, 1);
}

bool http_buf_put_size(http_buf_t* buf, size_t value) {
	char digits[32];
	size_t count = 0;

	do {
		digits[count++] = (char)('0' + value % 10);
		value /= 10;
	} while (value);

	while (count) {
		if (!http_buf_putc(buf, digits[--count])) {
			return false;
		}
	}

	return true;
}

char* http_strndup(const char* text, size_t len) {
	if (!text) {
		return NULL;
	}

	char* out = malloc(len + 1);
	if (!out) {
		return NULL;
	}

	memcpy(out, text, len);
	out[len] = '\0';

	return out;
}

char* http_trim(char* text) {
	if (!text) {
		return NULL;
	}

	while (http_is_space(*text)) {
		text++;
	}

	char* end = text + strlen(text);
	while (end > text && http_is_space(end[-1])) {
		end--;
	}

	*end = '\0';

	return text;
}

bool http_headers_add(
	http_header_t** headers,
	size_t* count,
	size_t* capacity,
	const char* name, size_t name_len,
	const char* value, size_t value_len
) {
	if (!headers || !count || !capacity || !name || name_len == 0 || (!value && value_len > 0)) {
		return false;
	}

	if (*count >= HTTP_MAX_HEADERS) {
		return false;
	}

	if (*count == *capacity) {
		size_t cap = *capacity ? *capacity * 2 : 8;

		if (cap > HTTP_MAX_HEADERS) {
			cap = HTTP_MAX_HEADERS;
		}

		http_header_t* grown = realloc(*headers, cap * sizeof(*grown));

		if (!grown) {
			return false;
		}

		*headers = grown;
		*capacity = cap;
	}

	char* stored_name = http_strndup(name, name_len);

	if (!stored_name) {
		return false;
	}

	char* stored_value = http_strndup(value ? value : "", value_len);

	if (!stored_value) {
		free(stored_name);
		return false;
	}

	(*headers)[*count].name = stored_name;
	(*headers)[*count].value = stored_value;
	(*count)++;

	return true;
}

void http_headers_free(http_header_t* headers, size_t count) {
	if (!headers) {
		return;
	}

	for (size_t i = 0; i < count; i++) {
		free(headers[i].name);
		free(headers[i].value);
	}

	free(headers);
}

const char* http_headers_get(const http_header_t* headers, size_t count, const char* name) {
	if (!headers || !name) {
		return NULL;
	}

	for (size_t i = 0; i < count; i++) {
		if (headers[i].name && strcasecmp(headers[i].name, name) == 0) {
			return headers[i].value;
		}
	}

	return NULL;
}

bool http_header_has_token(const char* value, const char* token) {
	if (!value || !token || !*token) {
		return false;
	}

	size_t token_len = strlen(token);

	while (*value) {
		while (*value && (http_is_space(*value) || *value == ',')) {
			value++;
		}

		const char* start = value;

		while (*value && *value != ',' && *value != ';' && !http_is_space(*value)) {
			value++;
		}

		size_t len = (size_t)(value - start);
		if (len == token_len && strncasecmp(start, token, len) == 0) {
			return true;
		}

		while (*value && *value != ',') {
			value++;
		}
	}

	return false;
}

int http_read_line(net_t* net, char* line, size_t line_len) {
	if (!net || !line || line_len < 2) {
		return HTTP_ERR_ARG;
	}

	size_t len = 0;
	for (;;) {
		char c;

		if (!net_read(net, &c, 1)) {
			return HTTP_ERR_RECV;
		}

		if (c == '\n') {
			if (len > 0 && line[len - 1] == '\r') {
				len--;
			}

			line[len] = '\0';
			return (int)len;
		}

		if (c == '\0') {
			return HTTP_ERR_PROTOCOL;
		}

		if (len + 1 >= line_len) {
			return HTTP_ERR_TOO_LARGE;
		}

		line[len++] = c;
	}
}

int http_read_headers(net_t* net, http_header_t** headers, size_t* count) {
	if (!net || !headers || !count) {
		return HTTP_ERR_ARG;
	}

	*headers = NULL;
	*count = 0;

	size_t capacity = 0;
	size_t bytes = 0;
	char line[HTTP_MAX_LINE];

	for (;;) {
		int len = http_read_line(net, line, sizeof(line));
		if (len < 0) {
			http_headers_free(*headers, *count);
			*headers = NULL;
			*count = 0;
			return len;
		}

		if (len == 0) {
			return HTTP_OK;
		}

		bytes += (size_t)len + 2;
		if (bytes > HTTP_MAX_HEADER_BYTES) {
			http_headers_free(*headers, *count);
			*headers = NULL;
			*count = 0;
			return HTTP_ERR_TOO_LARGE;
		}

		char* colon = strchr(line, ':');
		if (!colon || colon == line) {
			http_headers_free(*headers, *count);
			*headers = NULL;
			*count = 0;
			return HTTP_ERR_PROTOCOL;
		}

		size_t name_len = (size_t)(colon - line);
		if (memchr(line, ' ', name_len) || memchr(line, '\t', name_len)) {
			http_headers_free(*headers, *count);
			*headers = NULL;
			*count = 0;
			return HTTP_ERR_PROTOCOL;
		}

		char* value = http_trim(colon + 1);
		if (!http_headers_add(headers, count, &capacity, line, name_len, value, strlen(value))) {
			http_headers_free(*headers, *count);
			*headers = NULL;
			*count = 0;
			return HTTP_ERR_TOO_LARGE;
		}
	}
}

int http_read_body_known(net_t* net, size_t length, char** body, size_t* body_len) {
	if (!net || !body || !body_len) {
		return HTTP_ERR_ARG;
	}

	*body = NULL;
	*body_len = 0;

	if (length > HTTP_MAX_BODY) {
		return HTTP_ERR_TOO_LARGE;
	}

	char* data = malloc(length + 1);
	if (!data) {
		return HTTP_ERR_NOMEM;
	}

	if (length > 0 && !net_read(net, data, length)) {
		free(data);
		return HTTP_ERR_RECV;
	}

	data[length] = '\0';
	*body = data;
	*body_len = length;

	return HTTP_OK;
}

int http_read_body_chunked(net_t* net, char** body, size_t* body_len) {
	if (!net || !body || !body_len) {
		return HTTP_ERR_ARG;
	}

	*body = NULL;
	*body_len = 0;

	http_buf_t buf;
	http_buf_init(&buf);

	char line[256];

	for (;;) {
		int len = http_read_line(net, line, sizeof(line));
		if (len < 0) {
			http_buf_free(&buf);
			return len;
		}

		size_t chunk;
		if (!http_parse_hex_size(line, &chunk)) {
			http_buf_free(&buf);
			return HTTP_ERR_PROTOCOL;
		}

		if (chunk == 0) {
			size_t trailer_bytes = 0;

			for (;;) {
				len = http_read_line(net, line, sizeof(line));
				if (len < 0) {
					http_buf_free(&buf);
					return len;
				}

				if (len == 0) {
					break;
				}

				trailer_bytes += (size_t)len + 2;

				if (trailer_bytes > HTTP_MAX_HEADER_BYTES) {
					http_buf_free(&buf);
					return HTTP_ERR_TOO_LARGE;
				}
			}

			break;
		}

		if (chunk > HTTP_MAX_BODY - buf.len) {
			http_buf_free(&buf);
			return HTTP_ERR_TOO_LARGE;
		}

		if (!http_buf_reserve(&buf, chunk + 2)) {
			http_buf_free(&buf);
			return HTTP_ERR_NOMEM;
		}

		if (!net_read(net, buf.data + buf.len, chunk)) {
			http_buf_free(&buf);
			return HTTP_ERR_RECV;
		}

		buf.len += chunk;

		len = http_read_line(net, line, sizeof(line));
		if (len < 0) {
			http_buf_free(&buf);
			return len;
		}

		if (len != 0) {
			http_buf_free(&buf);
			return HTTP_ERR_PROTOCOL;
		}
	}

	if (!http_buf_reserve(&buf, 1)) {
		http_buf_free(&buf);
		return HTTP_ERR_NOMEM;
	}

	buf.data[buf.len] = '\0';
	*body = buf.data;
	*body_len = buf.len;

	return HTTP_OK;
}

int http_read_body_close(net_t* net, char** body, size_t* body_len) {
	if (!net || !body || !body_len) {
		return HTTP_ERR_ARG;
	}

	*body = NULL;
	*body_len = 0;

	http_buf_t buf;
	http_buf_init(&buf);

	for (;;) {
		if (buf.len >= HTTP_MAX_BODY) {
			http_buf_free(&buf);
			return HTTP_ERR_TOO_LARGE;
		}

		if (!http_buf_reserve(&buf, 1)) {
			http_buf_free(&buf);
			return HTTP_ERR_NOMEM;
		}

		char c;

		if (!net_read(net, &c, 1)) {
			break;
		}

		buf.data[buf.len++] = c;
	}

	if (!http_buf_reserve(&buf, 1)) {
		http_buf_free(&buf);
		return HTTP_ERR_NOMEM;
	}

	buf.data[buf.len] = '\0';
	*body = buf.data;
	*body_len = buf.len;

	return HTTP_OK;
}

bool http_parse_size(const char* text, size_t* value_out) {
	if (!text || !value_out) {
		return false;
	}

	size_t value = 0;
	bool any = false;

	while (*text >= '0' && *text <= '9') {
		size_t digit = (size_t)(*text - '0');

		if (value > (SIZE_MAX - digit) / 10) {
			return false;
		}

		value = value * 10 + digit;
		any = true;
		text++;
	}

	while (http_is_space(*text)) {
		text++;
	}

	if (!any || *text != '\0') {
		return false;
	}

	*value_out = value;

	return true;
}

bool http_parse_hex_size(const char* text, size_t* value_out) {
	if (!text || !value_out) {
		return false;
	}

	while (http_is_space(*text)) {
		text++;
	}

	size_t value = 0;
	bool any = false;

	for (;;) {
		char c = *text;
		size_t digit;

		if (c >= '0' && c <= '9') {
			digit = (size_t)(c - '0');
		} else if (c >= 'a' && c <= 'f') {
			digit = (size_t)(c - 'a' + 10);
		} else if (c >= 'A' && c <= 'F') {
			digit = (size_t)(c - 'A' + 10);
		} else {
			break;
		}

		if (value > (SIZE_MAX - digit) / 16) {
			return false;
		}

		value = value * 16 + digit;
		any = true;
		text++;
	}

	while (http_is_space(*text)) {
		text++;
	}

	if (!any || (*text != '\0' && *text != ';')) {
		return false;
	}

	*value_out = value;

	return true;
}
