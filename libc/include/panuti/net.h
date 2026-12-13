/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_NET_H
#define _PANUTI_NET_H

#include <stddef.h>

#if defined(__cplusplus)
extern "C" {
#endif

typedef struct net net_t;

// make a tcp network connection
net_t* net_tcp_clone();
// make a udp network connection
net_t* net_udp_clone();
// make a raw ip network connection
net_t* net_ip_clone();

// get tcp network from network no
net_t* net_tcp_no(int no);

// connect the tcp/udp network to an ip port
bool net_connect(net_t* net, const char* ipaddr, int port);
// connect the raw ip network to an ip
bool net_ip_connect(net_t* net, const char* protocol, const char* ipaddr);

// make a tcp network accept connections from port
bool net_announce(net_t* net, int port);
// reterive incoming tcp connections
int net_listen(net_t* net);

// write to the network
bool net_write(net_t* net, const char* data, size_t len);
// read from the network
bool net_read(net_t* net, char* data_out, size_t len);

// close the network connection
bool net_hangup(net_t* net);

#if defined(__cplusplus)
}
#endif

#endif