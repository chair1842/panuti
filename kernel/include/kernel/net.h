/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_NET_H
#define _KERNEL_NET_H

#include <stddef.h>

typedef struct net_request net_request_t;
typedef void (*net_request_fn_t)(net_request_t* req, void* data);

int net_init(void);
int net_call(net_request_fn_t fn, void* data, size_t size);
void net_request_complete(net_request_t* req, int result);
int net_post(net_request_fn_t fn, const void* data, size_t size);

#endif
