/* SPDX-License-Identifier: BSD-3-Clause */

#include <dnsd/dnsd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <libhttp/http.h>
#include <panuti/net.h>
#include "http_internal.h"

static bool http_client_build_request(
	http_buf_t* buf,
	const char* method,
	const char* host,
	int port,
	const char* target,
	const http_header_t* headers,
	size_t header_count,
	size_t body_len
) {
	if (
		!http_buf_puts(buf, method) ||
		!http_buf_putc(buf, ' ') ||
		!http_buf_puts(buf, target) ||
		!http_buf_puts(buf, " " HTTP_VERSION "\r\n") ||
		!http_buf_puts(buf, "Host: ") ||
		!http_buf_puts(buf, host)
	) {
		return false;
	}

	if (port != HTTP_DEFAULT_PORT) {
		if (!http_buf_putc(buf, ':') || !http_buf_put_size(buf, (size_t)port)) {
			return false;
		}
	}

	if (
		!http_buf_puts(buf, "\r\nUser-Agent: libhttp/0.1\r\n") ||
		!http_buf_puts(buf, "Accept: */*\r\n") ||
		!http_buf_puts(buf, "Accept-Encoding: identity\r\n") ||
		!http_buf_puts(buf, "Connection: close\r\n") ||
		!http_buf_puts(buf, "Content-Length: ") ||
		!http_buf_put_size(buf, body_len) ||
		!http_buf_puts(buf, "\r\n")
	) {
		return false;
	}

	for (size_t i = 0; i < header_count; i++) {
		if (!headers[i].name || !headers[i].value) {
			return false;
		}

		if (
			!http_buf_puts(buf, headers[i].name) ||
			!http_buf_puts(buf, ": ") ||
			!http_buf_puts(buf, headers[i].value) ||
			!http_buf_puts(buf, "\r\n")
		) {
			return false;
		}
	}

	return http_buf_puts(buf, "\r\n");
}

static int http_client_parse_status(const char* line, http_client_response_t* response) {
	if (!line || !response) {
		return HTTP_ERR_ARG;
	}

	if (strncmp(line, "HTTP/", 5) != 0) {
		return HTTP_ERR_PROTOCOL;
	}

	char* space = strchr(line, ' ');
	if (!space) {
		return HTTP_ERR_PROTOCOL;
	}

	char* status = space + 1;

	while (*status == ' ') {
		status++;
	}

	if (
		status[0] < '0' ||
		status[0] > '9' ||
		status[1] < '0' ||
		status[1] > '9' ||
		status[2] < '0' || 
		status[2] > '9'
	) {
		return HTTP_ERR_PROTOCOL;
	}

	if (status[3] != '\0' && status[3] != ' ') {
		return HTTP_ERR_PROTOCOL;
	}

	int code = (status[0] - '0') * 100 + (status[1] - '0') * 10 + (status[2] - '0');
	if (code < 100) {
		return HTTP_ERR_PROTOCOL;
	}

	const char* reason = status + 3;
	while (*reason == ' ') {
		reason++;
	}

	const char* text = *reason ? reason : http_status_text(code);

	response->reason = strdup(text);
	if (!response->reason) {
		return HTTP_ERR_NOMEM;
	}

	response->status = code;

	return HTTP_OK;
}

static int http_client_read_response(net_t* net, const char* method, http_client_response_t* response) {
	char line[HTTP_MAX_LINE];
	int len = http_read_line(net, line, sizeof(line));

	if (len < 0) {
		return len;
	}

	int rc = http_client_parse_status(line, response);

	if (rc != HTTP_OK) {
		return rc;
	}

	rc = http_read_headers(net, &response->headers, &response->header_count);

	if (rc != HTTP_OK) {
		return rc;
	}

	bool no_body = strcasecmp(method, "HEAD") == 0 ||
		response->status == 204 ||
		response->status == 304 ||
		(response->status >= 100 && response->status < 200);

	if (no_body) {
		return http_read_body_known(net, 0, &response->body, &response->body_len);
	}

	const char* transfer_encoding = http_client_header(response, "Transfer-Encoding");
	const char* content_length = http_client_header(response, "Content-Length");
	if (transfer_encoding && http_header_has_token(transfer_encoding, "chunked")) {
		return http_read_body_chunked(net, &response->body, &response->body_len);
	}

	if (content_length) {
		size_t length;

		if (!http_parse_size(content_length, &length)) {
			return HTTP_ERR_BODY;
		}

		return http_read_body_known(net, length, &response->body, &response->body_len);
	}

	return http_read_body_close(net, &response->body, &response->body_len);
}

int http_request(
	const char* method,
	const char* url,
	const http_header_t* headers, size_t header_count,
	const void* body, size_t body_len,
	http_client_response_t* response
) {
	if (!method || !*method || !url || !response || (!body && body_len > 0)) {
		return HTTP_ERR_ARG;
	}

	if (!headers && header_count > 0) {
		return HTTP_ERR_ARG;
	}

	if (body_len > HTTP_MAX_BODY) {
		return HTTP_ERR_TOO_LARGE;
	}

	memset(response, 0, sizeof(*response));

	char host[256];
	char target[HTTP_MAX_URL];
	int port;

	int rc = http_url_parse(url, host, sizeof(host), &port, target, sizeof(target));
	if (rc != HTTP_OK) {
		return rc;
	}

	char address[DNSD_IP_MAX];
	rc = dnsd_resolve(host, address);
	if (rc != DNSD_OK) {
		return HTTP_ERR_RESOLVE;
	}

	net_t* net = net_tcp_clone();
	if (!net) {
		return HTTP_ERR_CONNECT;
	}

	if (!net_connect(net, address, port)) {
		net_hangup(net);
		return HTTP_ERR_CONNECT;
	}

	http_buf_t request;
	http_buf_init(&request);

	if (!http_client_build_request(&request, method, host, port, target, headers, header_count, body_len)) {
		http_buf_free(&request);
		net_hangup(net);
		return HTTP_ERR_NOMEM;
	}

	if (!net_write(net, request.data, request.len)) {
		http_buf_free(&request);
		net_hangup(net);
		return HTTP_ERR_SEND;
	}

	http_buf_free(&request);

	if (body_len > 0 && !net_write(net, body, body_len)) {
		net_hangup(net);
		return HTTP_ERR_SEND;
	}

	rc = http_client_read_response(net, method, response);

	net_hangup(net);

	if (rc != HTTP_OK) {
		http_client_response_free(response);
	}

	return rc;
}

int http_get(const char* url, http_client_response_t* response) {
	return http_request("GET", url, NULL, 0, NULL, 0, response);
}

int http_post(
	const char* url,
	const char* content_type,
	const void* body, size_t body_len,
	http_client_response_t* response
) {
	http_header_t header;

	header.name = "Content-Type";
	header.value = (char*)content_type;

	if (content_type) {
		return http_request("POST", url, &header, 1, body, body_len, response);
	}

	return http_request("POST", url, NULL, 0, body, body_len, response);
}

const char* http_client_header(const http_client_response_t* response, const char* name) {
	if (!response) {
		return NULL;
	}

	return http_headers_get(response->headers, response->header_count, name);
}

void http_client_response_free(http_client_response_t* response) {
	if (!response) {
		return;
	}

	free(response->reason);
	http_headers_free(response->headers, response->header_count);
	free(response->body);

	memset(response, 0, sizeof(*response));
}
