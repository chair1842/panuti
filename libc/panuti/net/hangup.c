/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include "shared.h"

bool net_hangup(net_t* net) {
	if (!net) {
		return false;
	}

	int fd = net_internal_open_at(net->kind, net->no, "hangup");
	bool ok = fd >= 0;
	if (fd >= 0) {
		if (activate(fd) < 0) {
			ok = false;
		}

		handle_close(fd);
	}

	net_internal_release(net);

	return ok;
}
