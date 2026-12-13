/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include <stdlib.h>
#include "shared.h"

bool net_internal_format_path(net_kind_t kind, int no, const char* file, char* out, size_t len) {
	static const char* const names[] = { "tcp", "udp", "ip" };
	if ((unsigned)kind >= sizeof(names) / sizeof(names[0]) || !file) {
		return false;
	}

	size_t pos = 0;

#define PUT(str) \
	do { \
		const char* put_ = (str); \
		while (*put_) { \
			if (pos + 1 >= len) { \
				return false; \
			} \
			out[pos++] = *put_++; \
		} \
	} while (0)

	PUT("/net/");
	PUT(names[kind]);

	if (no >= 0) {
		char digits[12];
		size_t count = 0;

		do {
			digits[count++] = (char)('0' + no % 10);
			no /= 10;
		} while (no);

		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = '/';

		while (count) {
			if (pos + 1 >= len) {
				return false;
			}

			out[pos++] = digits[--count];
		}
	}

	if (pos + 1 >= len) {
		return false;
	}

	out[pos++] = '/';
	PUT(file);
	out[pos] = '\0';

#undef PUT

	return true;
}

bool net_internal_format_connect(const char* ipaddr, int port, char* out, size_t len) {
	if (!ipaddr || !*ipaddr) {
		return false;
	}

	size_t pos = 0;

	while (*ipaddr) {
		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = *ipaddr++;
	}

	if (pos + 1 >= len) {
		return false;
	}

	out[pos++] = ' ';

	char digits[12];
	size_t count = 0;

	do {
		digits[count++] = (char)('0' + port % 10);
		port /= 10;
	} while (port);

	while (count) {
		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = digits[--count];
	}

	if (pos + 1 >= len) {
		return false;
	}

	out[pos++] = '\n';
	out[pos] = '\0';

	return true;
}

bool net_internal_format_raw_connect(const char* protocol, const char* ipaddr, char* out, size_t len) {
	if (!protocol || !*protocol) {
		return false;
	}

	size_t pos = 0;

	while (*protocol) {
		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = *protocol++;
	}

	if (ipaddr && *ipaddr) {
		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = ' ';

		while (*ipaddr) {
			if (pos + 1 >= len) {
				return false;
			}

			out[pos++] = *ipaddr++;
		}
	}

	if (pos + 1 >= len) {
		return false;
	}

	out[pos++] = '\n';
	out[pos] = '\0';

	return true;
}

bool net_internal_format_port(int port, char* out, size_t len) {
	char digits[12];
	size_t count = 0;
	size_t pos = 0;

	do {
		digits[count++] = (char)('0' + port % 10);
		port /= 10;
	} while (port);

	while (count) {
		if (pos + 1 >= len) {
			return false;
		}

		out[pos++] = digits[--count];
	}

	if (pos + 1 >= len) {
		return false;
	}

	out[pos++] = '\n';
	out[pos] = '\0';

	return true;
}

bool net_internal_parse_no(const char* text, size_t len, int* no) {
	size_t i = 0;

	while (i < len && (text[i] == ' ' || text[i] == '\t')) {
		i++;
	}

	if (i >= len || text[i] < '0' || text[i] > '9') {
		return false;
	}

	int value = 0;

	while (i < len && text[i] >= '0' && text[i] <= '9') {
		value = value * 10 + (text[i] - '0');
		i++;
	}

	while (i < len && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r')) {
		i++;
	}

	if (i != len) {
		return false;
	}

	*no = value;
	return true;
}

int net_internal_open_at(net_kind_t kind, int no, const char* file) {
	char path[64];

	if (!net_internal_format_path(kind, no, file, path, sizeof(path))) {
		return -1;
	}

	return handle_open(path);
}

bool net_internal_write_file(net_t* net, const char* file, const char* data, size_t len) {
	int fd = net_internal_open_at(net->kind, net->no, file);

	if (fd < 0) {
		return false;
	}

	int ret = handle_write(fd, data, len);

	handle_close(fd);

	return ret >= 0 && (size_t)ret == len;
}

net_t* net_internal_open_no(net_kind_t kind, int no) {
	if (no < 0) {
		return nullptr;
	}

	net_t* net = malloc(sizeof(*net));

	if (!net) {
		return nullptr;
	}

	net->kind = kind;
	net->no = no;
	net->data_fd = net_internal_open_at(kind, no, "data");
	net->listen_fd = -1;

	if (net->data_fd < 0) {
		free(net);
		return nullptr;
	}

	return net;
}

net_t* net_internal_clone(net_kind_t kind) {
	int fd = net_internal_open_at(kind, -1, "clone");

	if (fd < 0) {
		return nullptr;
	}

	char text[16];
	int len = handle_read(fd, text, sizeof(text) - 1);
	net_t* net = nullptr;

	if (len > 0) {
		text[len] = '\0';

		int no;

		if (net_internal_parse_no(text, (size_t)len, &no)) {
			net = net_internal_open_no(kind, no);
		}
	}

	handle_close(fd);

	return net;
}

void net_internal_release(net_t* net) {
	if (!net) {
		return;
	}

	if (net->listen_fd >= 0) {
		handle_close(net->listen_fd);
	}

	if (net->data_fd >= 0) {
		handle_close(net->data_fd);
	}

	free(net);
}
