/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include "shared.h"

int net_listen(net_t* net) {
	if (!net || net->kind != NET_KIND_TCP) {
		return -1;
	}

	int fd = net_internal_open_at(net->kind, net->no, "listen");

	if (fd < 0) {
		return -1;
	}

	char text[16];
	int len = handle_read(fd, text, sizeof(text) - 1);

	if (len <= 0) {
		handle_close(fd);
		return -1;
	}

	text[len] = '\0';

	int no;

	if (!net_internal_parse_no(text, (size_t)len, &no)) {
		handle_close(fd);
		return -1;
	}

	if (net->listen_fd >= 0) {
		handle_close(net->listen_fd);
	}

	net->listen_fd = fd;

	return no;
}
