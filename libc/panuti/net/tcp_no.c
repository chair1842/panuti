/* SPDX-License-Identifier: BSD-3-Clause */

#include "shared.h"

net_t* net_tcp_no(int no) {
	return net_internal_open_no(NET_KIND_TCP, no);
}
