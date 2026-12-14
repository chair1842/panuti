/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <libhttp/http.h>
#include <panuti/net.h>
#include "http_internal.h"

struct http_server {
	net_t* listener;
	int port;
	http_handler_t handler;
	void* userdata;
};

static int http_server_read_request(net_t* net, http_server_request_t* request) {
	if (!net || !request) {
		return HTTP_ERR_ARG;
	}

	memset(request, 0, sizeof(*request));

	char line[HTTP_MAX_LINE];
	int len = http_read_line(net, line, sizeof(line));
	if (len < 0) {
		return len;
	}

	if (len == 0) {
		return HTTP_ERR_PROTOCOL;
	}

	char* method = line;
	char* first_space = strchr(method, ' ');

	if (!first_space) {
		return HTTP_ERR_PROTOCOL;
	}

	*first_space = '\0';

	char* target = first_space + 1;
	while (*target == ' ') {
		target++;
	}

	char* second_space = strchr(target, ' ');
	if (!second_space) {
		return HTTP_ERR_PROTOCOL;
	}

	*second_space = '\0';

	char* version = http_trim(second_space + 1);
	if (!*method || !*target || !*version) {
		return HTTP_ERR_PROTOCOL;
	}

	if (strncmp(version, "HTTP/", 5) != 0) {
		return HTTP_ERR_PROTOCOL;
	}

	request->method = strdup(method);
	request->target = strdup(target);
	request->version = strdup(version);

	if (!request->method || !request->target || !request->version) {
		http_server_request_free(request);
		return HTTP_ERR_NOMEM;
	}

	int rc = http_read_headers(net, &request->headers, &request->header_count);

	if (rc != HTTP_OK) {
		http_server_request_free(request);
		return rc;
	}

	const char* transfer_encoding = http_server_request_header(request, "Transfer-Encoding");
	const char* content_length = http_server_request_header(request, "Content-Length");
	if (transfer_encoding && http_header_has_token(transfer_encoding, "chunked")) {
		rc = http_read_body_chunked(net, &request->body, &request->body_len);
	} else if (content_length) {
		size_t length;

		if (!http_parse_size(content_length, &length)) {
			rc = HTTP_ERR_BODY;
		} else {
			rc = http_read_body_known(net, length, &request->body, &request->body_len);
		}
	} else {
		rc = http_read_body_known(net, 0, &request->body, &request->body_len);
	}

	if (rc != HTTP_OK) {
		http_server_request_free(request);
	}

	return rc;
}

static bool http_server_reserved_header(const char* name) {
	return strcasecmp(name, "Content-Length") == 0 ||
		strcasecmp(name, "Connection") == 0 ||
		strcasecmp(name, "Server") == 0 ||
		strcasecmp(name, "Transfer-Encoding") == 0;
}

static int http_server_write_response(
	net_t* net,
	const http_server_request_t* request,
	const http_server_response_t* response
) {
	if (!net || !response) {
		return HTTP_ERR_ARG;
	}

	int status = response->status;
	const char* reason = response->reason ? response->reason : http_status_text(status);
	size_t length = response->body_len;

	http_buf_t head;
	http_buf_init(&head);

	if (!http_buf_puts(&head, HTTP_VERSION " ") ||
		!http_buf_put_size(&head, (size_t)status) ||
		!http_buf_putc(&head, ' ') ||
		!http_buf_puts(&head, reason) ||
		!http_buf_puts(&head, "\r\nServer: libhttp/0.1\r\nConnection: close\r\nContent-Length: ") ||
		!http_buf_put_size(&head, length) ||
		!http_buf_puts(&head, "\r\n")
	) {
		http_buf_free(&head);
		return HTTP_ERR_NOMEM;
	}

	for (size_t i = 0; i < response->header_count; i++) {
		if (!response->headers[i].name || !response->headers[i].value) {
			continue;
		}

		if (http_server_reserved_header(response->headers[i].name)) {
			continue;
		}

		if (!http_buf_puts(&head, response->headers[i].name)||
			!http_buf_puts(&head, ": ")||
			!http_buf_puts(&head, response->headers[i].value)||
			!http_buf_puts(&head, "\r\n")
		) {
			http_buf_free(&head);
			return HTTP_ERR_NOMEM;
		}
	}

	if (!http_buf_puts(&head, "\r\n")) {
		http_buf_free(&head);
		return HTTP_ERR_NOMEM;
	}

	bool head_request = request && request->method && strcasecmp(request->method, "HEAD") == 0;
	bool no_body = (status >= 100 && status < 200) || status == 204 || status == 304;

	if (!net_write(net, head.data, head.len)) {
		http_buf_free(&head);
		return HTTP_ERR_SEND;
	}

	http_buf_free(&head);

	if (!head_request && !no_body && length > 0 && !net_write(net, response->body, length)) {
		return HTTP_ERR_SEND;
	}

	return HTTP_OK;
}

static void http_server_send_error(net_t* net, int status, const char* text) {
	http_server_response_t response;
	http_server_response_init(&response);

	if (http_server_response_set(&response, status, NULL, "text/plain", text, strlen(text)) == HTTP_OK) {
		http_server_write_response(net, NULL, &response);
	}

	http_server_response_free(&response);
}

http_server_t* http_server_create(int port, http_handler_t handler, void* userdata) {
	if (port <= 0 || port > 65535 || !handler) {
		return NULL;
	}

	http_server_t* server = calloc(1, sizeof(*server));
	if (!server) {
		return NULL;
	}

	server->listener = net_tcp_clone();
	if (!server->listener) {
		free(server);
		return NULL;
	}

	if (!net_announce(server->listener, port)) {
		net_hangup(server->listener);
		free(server);
		return NULL;
	}

	server->port = port;
	server->handler = handler;
	server->userdata = userdata;

	return server;
}

int http_server_poll(http_server_t* server) {
	if (!server || !server->listener) {
		return HTTP_ERR_ARG;
	}

	int no = net_listen(server->listener);
	if (no < 0) {
		return HTTP_ERR_LISTEN;
	}

	net_t* connection = net_tcp_no(no);
	if (!connection) {
		return HTTP_ERR_CONNECT;
	}

	http_server_request_t request;
	int rc = http_server_read_request(connection, &request);
	if (rc != HTTP_OK) {
		if (rc != HTTP_ERR_RECV) {
			http_server_send_error(connection, 400, "Bad Request\n");
		}

		net_hangup(connection);
		return HTTP_OK;
	}

	http_server_response_t response;
	http_server_response_init(&response);

	server->handler(&request, &response, server->userdata);

	if (response.status < 100 || response.status > 999) {
		response.status = 200;
	}

	http_server_write_response(connection, &request, &response);

	http_server_request_free(&request);
	http_server_response_free(&response);

	net_hangup(connection);

	return HTTP_OK;
}

int http_server_run(http_server_t* server) {
	if (!server) {
		return HTTP_ERR_ARG;
	}

	for (;;) {
		int rc = http_server_poll(server);

		if (rc != HTTP_OK) {
			return rc;
		}
	}
}

void http_server_destroy(http_server_t* server) {
	if (!server) {
		return;
	}

	if (server->listener) {
		net_hangup(server->listener);
	}

	free(server);
}

void http_server_request_free(http_server_request_t* request) {
	if (!request) {
		return;
	}

	free(request->method);
	free(request->target);
	free(request->version);
	http_headers_free(request->headers, request->header_count);
	free(request->body);

	memset(request, 0, sizeof(*request));
}

const char* http_server_request_header(const http_server_request_t* request, const char* name) {
	if (!request) {
		return NULL;
	}

	return http_headers_get(request->headers, request->header_count, name);
}

void http_server_response_init(http_server_response_t* response) {
	if (!response) {
		return;
	}

	memset(response, 0, sizeof(*response));
	response->status = 200;
}

int http_server_response_set(
	http_server_response_t* response,
	int status,
	const char* reason,
	const char* content_type,
	const void* body, size_t body_len
) {
	if (!response || (!body && body_len > 0)) {
		return HTTP_ERR_ARG;
	}

	if (body_len > HTTP_MAX_BODY) {
		return HTTP_ERR_TOO_LARGE;
	}

	char* new_reason = NULL;
	char* new_body = NULL;

	if (reason) {
		new_reason = strdup(reason);
		if (!new_reason) {
			return HTTP_ERR_NOMEM;
		}
	}

	if (body_len > 0) {
		new_body = malloc(body_len + 1);
		if (!new_body) {
			free(new_reason);
			return HTTP_ERR_NOMEM;
		}

		memcpy(new_body, body, body_len);
		new_body[body_len] = '\0';
	}

	free(response->reason);
	free(response->body);

	response->reason = new_reason;
	response->body = new_body;
	response->body_len = body_len;
	response->status = status;

	if (content_type) {
		for (size_t i = 0; i < response->header_count; i++) {
			if (response->headers[i].name &&
				strcasecmp(response->headers[i].name, "Content-Type") == 0) {
				free(response->headers[i].name);
				free(response->headers[i].value);

				for (size_t j = i + 1; j < response->header_count; j++) {
					response->headers[j - 1] = response->headers[j];
				}

				response->header_count--;
				break;
			}
		}

		return http_server_response_add_header(response, "Content-Type", content_type);
	}

	return HTTP_OK;
}

int http_server_response_add_header(http_server_response_t* response, const char* name, const char* value) {
	if (!response || !name || !*name || !value) {
		return HTTP_ERR_ARG;
	}

	size_t capacity = response->header_count;

	if (
		!http_headers_add(
			&response->headers,
			&response->header_count,
			&capacity,
			name, strlen(name),
			value, strlen(value)
		)
	) {
		return HTTP_ERR_NOMEM;
	}

	return HTTP_OK;
}

void http_server_response_free(http_server_response_t* response) {
	if (!response) {
		return;
	}

	free(response->reason);
	http_headers_free(response->headers, response->header_count);
	free(response->body);

	memset(response, 0, sizeof(*response));
}
