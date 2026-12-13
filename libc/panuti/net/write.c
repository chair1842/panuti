/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include "shared.h"

bool net_write(net_t* net, const char* data, size_t len) {
	if (!net || net->data_fd < 0 || (!data && len > 0)) {
		return false;
	}

	int ret = handle_write(net->data_fd, data, len);

	return ret >= 0 && (size_t)ret == len;
}
