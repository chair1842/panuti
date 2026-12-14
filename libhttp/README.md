# libhttp

**Panuti HTTP library**

## Using the library

Link with `-lhttp -ldnsd` and include `<libhttp/http.h>`:

```c
#include <libhttp/http.h>

http_client_response_t response;

int rc = http_get("http://example.com/", &response);

if (rc != HTTP_OK) {
	printf("http: %s\n", http_strerror(rc));
	return 1;
}

printf("%d %s\n", response.status, response.reason);
printf("%.*s\n", (int)response.body_len, response.body);

http_client_response_free(&response);
```

`http_request()` accepts a method, a URL, extra headers, and an optional request
body:

```c
http_header_t headers[] = {
	{ "Content-Type", "text/plain" },
};

http_client_response_t response;
int rc = http_request(
	"PUT",
	"http://10.0.2.2:8080/notes/1",
	headers, 1,
	"hello", 5,
	&response
);
```

`http_client_header()` looks up a response header case-insensitively. The
library checks for `Transfer-Encoding: chunked` first, then `Content-Length`,
and finally falls back to reading until the connection closes. Response bodies
are capped at `HTTP_MAX_BODY` (16 MiB).

## Serving HTTP

A server is a listen port plus a callback:

```c
#include <libhttp/http.h>
#include <string.h>

static void handle(
	const http_server_request_t* request,
	http_server_response_t* response,
	void* userdata
) {
	(void)userdata;

	const char* body = "hello from panuti\n";

	http_server_response_set(
		response,
		200,
		NULL,
		"text/plain",
		body,
		strlen(body)
	);
}

int main(void) {
	http_server_t* server = http_server_create(8080, handle, NULL);

	if (!server) {
		printf("could not listen on port 8080\n");
		return 1;
	}

	int rc = http_server_run(server);

	http_server_destroy(server);

	return rc == HTTP_OK ? 0 : 1;
}
```

`http_server_run()` blocks forever while the listener works. Use
`http_server_poll()` to handle one connection at a time yourself.

Handlers can inspect the method, request target, version, headers, and body
through `request`. The body and all strings are owned by the library and are
freed after the handler returns. The response body set with
`http_server_response_set()` is copied, so the handler may pass stack or static
data.

Only `Content-Length` and chunked request bodies are accepted. Request bodies
and response bodies are capped at `HTTP_MAX_BODY`. Malformed requests receive a
`400 Bad Request`.