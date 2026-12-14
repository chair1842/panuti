/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef LIBHTTP_INTERNAL_H
#define LIBHTTP_INTERNAL_H

#include <libhttp/http.h>
#include <panuti/net.h>
#include <stddef.h>

typedef struct http_buf {
	char* data;
	size_t len;
	size_t cap;
} http_buf_t;

void http_buf_init(http_buf_t* buf);
void http_buf_free(http_buf_t* buf);
bool http_buf_append(http_buf_t* buf, const void* data, size_t len);
bool http_buf_puts(http_buf_t* buf, const char* text);
bool http_buf_putc(http_buf_t* buf, char c);
bool http_buf_put_size(http_buf_t* buf, size_t value);
char* http_strndup(const char* text, size_t len);
char* http_trim(char* text);
bool http_headers_add(
	http_header_t** headers,
	size_t* count,
	size_t* capacity,
	const char* name, size_t name_len,
	const char* value, size_t value_len
);
void http_headers_free(http_header_t* headers, size_t count);
const char* http_headers_get(const http_header_t* headers, size_t count, const char* name);
bool http_header_has_token(const char* value, const char* token);
int http_read_line(net_t* net, char* line, size_t line_len);
int http_read_headers(net_t* net, http_header_t** headers, size_t* count);
int http_read_body_known(net_t* net, size_t length, char** body, size_t* body_len);
int http_read_body_chunked(net_t* net, char** body, size_t* body_len);
int http_read_body_close(net_t* net, char** body, size_t* body_len);
bool http_parse_size(const char* text, size_t* value_out);
bool http_parse_hex_size(const char* text, size_t* value_out);

#endif
