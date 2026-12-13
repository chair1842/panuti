/* SPDX-License-Identifier: BSD-3-Clause */

#include <string.h>
#include "shared.h"

bool net_ip_connect(net_t* net, const char* protocol, const char* ipaddr) {
	if (!net || net->kind != NET_KIND_IP || !protocol || !*protocol) {
		return false;
	}

	char text[64];

	if (!net_internal_format_raw_connect(protocol, ipaddr, text, sizeof(text))) {
		return false;
	}

	return net_internal_write_file(net, "connect", text, strlen(text));
}
