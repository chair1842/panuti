/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef LIBHTTP_HTTP_H
#define LIBHTTP_HTTP_H

#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

#define HTTP_VERSION "HTTP/1.1"
#define HTTP_DEFAULT_PORT 80

#define HTTP_MAX_URL 2048
#define HTTP_MAX_LINE 4096
#define HTTP_MAX_HEADER_BYTES 16384
#define HTTP_MAX_HEADERS 128
#define HTTP_MAX_BODY (16u * 1024u * 1024u)

#define HTTP_OK 0
#define HTTP_ERR_ARG -1
#define HTTP_ERR_URL -2
#define HTTP_ERR_SCHEME -3
#define HTTP_ERR_RESOLVE -4
#define HTTP_ERR_CONNECT -5
#define HTTP_ERR_SEND -6
#define HTTP_ERR_RECV -7
#define HTTP_ERR_PROTOCOL -8
#define HTTP_ERR_NOMEM -9
#define HTTP_ERR_TOO_LARGE -10
#define HTTP_ERR_BODY -11
#define HTTP_ERR_LISTEN -12

typedef struct http_header {
	char* name;
	char* value;
} http_header_t;

typedef struct http_client_response {
	int status;
	char* reason;
	http_header_t* headers;
	size_t header_count;
	char* body;
	size_t body_len;
} http_client_response_t;

typedef struct http_server_request {
	char* method;
	char* target;
	char* version;
	http_header_t* headers;
	size_t header_count;
	char* body;
	size_t body_len;
} http_server_request_t;

typedef struct http_server_response {
	int status;
	char* reason;
	http_header_t* headers;
	size_t header_count;
	char* body;
	size_t body_len;
} http_server_response_t;

typedef struct http_server http_server_t;

typedef void (*http_handler_t)(
	const http_server_request_t* request,
	http_server_response_t* response,
	void* userdata
);

int http_url_parse(const char* url, char* host, size_t host_len, int* port, char* path, size_t path_len);

int http_request(
	const char* method,
	const char* url,
	const http_header_t* headers, size_t header_count,
	const void* body, size_t body_len,
	http_client_response_t* response
);

int http_get(const char* url, http_client_response_t* response);

int http_post(
	const char* url,
	const char* content_type,
	const void* body, size_t body_len,
	http_client_response_t* response
);

const char* http_client_header(
	const http_client_response_t* response,
	const char* name
);

void http_client_response_free(http_client_response_t* response);
http_server_t* http_server_create(int port, http_handler_t handler, void* userdata);
int http_server_poll(http_server_t* server);
int http_server_run(http_server_t* server);
void http_server_destroy(http_server_t* server);
void http_server_request_free(http_server_request_t* request);
const char* http_server_request_header(const http_server_request_t* request, const char* name);
void http_server_response_init(http_server_response_t* response);
int http_server_response_set(
	http_server_response_t* response,
	int status,
	const char* reason,
	const char* content_type,
	const void* body, size_t body_len
);

int http_server_response_add_header(
	http_server_response_t* response,
	const char* name,
	const char* value
);

void http_server_response_free(http_server_response_t* response);
const char* http_status_text(int status);
const char* http_strerror(int err);

#if defined(__cplusplus)
}
#endif

#endif
