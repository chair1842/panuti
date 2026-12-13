/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_NET_SHARED_H
#define _PANUTI_NET_SHARED_H

#include <panuti/net.h>

typedef enum {
	NET_KIND_TCP,
	NET_KIND_UDP,
	NET_KIND_IP,
} net_kind_t;

struct net {
	net_kind_t kind;
	int no;
	int data_fd;
	int listen_fd;
};

int net_internal_open_at(net_kind_t kind, int no, const char* file);
net_t* net_internal_open_no(net_kind_t kind, int no);
net_t* net_internal_clone(net_kind_t kind);
bool net_internal_write_file(net_t* net, const char* file, const char* data, size_t len);
bool net_internal_parse_no(const char* text, size_t len, int* no);
void net_internal_release(net_t* net);
bool net_internal_format_path(net_kind_t kind, int no, const char* file, char* out, size_t len);
bool net_internal_format_connect(const char* ipaddr, int port, char* out, size_t len);
bool net_internal_format_raw_connect(const char* protocol, const char* ipaddr, char* out, size_t len);
bool net_internal_format_port(int port, char* out, size_t len);

#endif
