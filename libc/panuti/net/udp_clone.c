/* SPDX-License-Identifier: BSD-3-Clause */

#include "shared.h"

net_t* net_udp_clone() {
	return net_internal_clone(NET_KIND_UDP);
}
