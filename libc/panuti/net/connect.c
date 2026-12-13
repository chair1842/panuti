/* SPDX-License-Identifier: BSD-3-Clause */

#include <string.h>
#include "shared.h"

bool net_connect(net_t* net, const char* ipaddr, int port) {
	if (!net || (net->kind != NET_KIND_TCP && net->kind != NET_KIND_UDP)) {
		return false;
	}

	if (!ipaddr || !*ipaddr || port <= 0 || port > 65535) {
		return false;
	}

	char text[64];
	if (!net_internal_format_connect(ipaddr, port, text, sizeof(text))) {
		return false;
	}

	return net_internal_write_file(net, "connect", text, strlen(text));
}
