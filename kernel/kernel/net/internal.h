/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _NET_INTERNAL_H
#define _NET_INTERNAL_H

#include <lwip/netif.h>
#include <stdint.h>

struct netif* net_get_netif(uint32_t index);
void netfs_init(void);
void net_tcp_init(void);
void net_udp_init(void);
void net_ip_init(void);

#endif
