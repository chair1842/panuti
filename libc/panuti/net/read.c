/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include "shared.h"

bool net_read(net_t* net, char* data_out, size_t len) {
	if (!net || net->data_fd < 0 || (!data_out && len > 0)) {
		return false;
	}

	if (len == 0) {
		return true;
	}

	if (net->kind == NET_KIND_TCP) {
		size_t done = 0;

		while (done < len) {
			int ret = handle_read(net->data_fd, data_out + done, len - done);

			if (ret <= 0) {
				return false;
			}

			done += (size_t)ret;
		}

		return true;
	}

	return handle_read(net->data_fd, data_out, len) > 0;
}
