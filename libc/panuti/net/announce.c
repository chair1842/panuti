/* SPDX-License-Identifier: BSD-3-Clause */

#include <string.h>
#include "shared.h"

bool net_announce(net_t* net, int port) {
	if (!net || net->kind != NET_KIND_TCP || port <= 0 || port > 65535) {
		return false;
	}

	char text[16];
	if (!net_internal_format_port(port, text, sizeof(text))) {
		return false;
	}

	return net_internal_write_file(net, "announce", text, strlen(text));
}
