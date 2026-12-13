/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <kernel/net.h>
#include <kernel/nic.h>
#include <lwip/ip4_addr.h>
#include <panuti/errno.h>
#include <stdio.h>
#include <string.h>
#include "internal.h"
#include <lwip/dns.h>

typedef enum {
	NETFS_MAC,
	NETFS_IP,
	NETFS_GATEWAY,
	NETFS_DNS,
	NETFS_LINK,
	NETFS_KINDS,
} netfs_kind_t;

typedef struct {
	uint32_t index;
	netfs_kind_t kind;
} netfs_file_t;

typedef struct {
	netfs_file_t file;
	char text[20];
	size_t len;
	size_t pos;
} netfs_handle_t;

static netfs_file_t netfs_files[NIC_MAX][NETFS_KINDS];

static void netfs_putchar(char c, void* extra) {
	netfs_handle_t* h = (netfs_handle_t*)extra;

	if (h->len < sizeof(h->text)) {
		h->text[h->len++] = c;
	}
}

static void netfs_render(net_request_t* req, void* data) {
	netfs_handle_t* h = (netfs_handle_t*)data;
	struct netif* netif = net_get_netif(h->file.index);
	char addr[IP4ADDR_STRLEN_MAX];

	if (!netif) {
		net_request_complete(req, -1);
		return;
	}

	switch (h->file.kind) {
	case NETFS_MAC:
		fctprintf(
			netfs_putchar, h, "%02x:%02x:%02x:%02x:%02x:%02x\n",
			netif->hwaddr[0], netif->hwaddr[1], netif->hwaddr[2],
			netif->hwaddr[3], netif->hwaddr[4], netif->hwaddr[5]
		);
		
		break;
	case NETFS_IP:
		ip4addr_ntoa_r(netif_ip4_addr(netif), addr, sizeof(addr));
		fctprintf(netfs_putchar, h, "%s\n", addr);
		break;
	case NETFS_GATEWAY:
		ip4addr_ntoa_r(netif_ip4_gw(netif), addr, sizeof(addr));
		fctprintf(netfs_putchar, h, "%s\n", addr);
		break;
	case NETFS_DNS:
		ip4addr_ntoa_r(dns_getserver(0), addr, sizeof(addr));
		fctprintf(netfs_putchar, h, "%s\n", addr);
		break;
	case NETFS_LINK:
		fctprintf(netfs_putchar, h, "%s\n", netif_is_up(netif) && netif_is_link_up(netif) ? "up" : "down");
		break;
	default:
		net_request_complete(req, -1);
		return;
	}

	net_request_complete(req, 0);
}

static int netfs_open(void* impl, void** out_impl) {
	netfs_handle_t args = { .file = *(const netfs_file_t*)impl };
	if (net_call(netfs_render, &args, sizeof(args)) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	netfs_handle_t* h = kmalloc(sizeof(*h), alignof(netfs_handle_t));
	if (!h) {
		return PANUTIERRNO_PLAINERR;
	}

	*h = args;
	*out_impl = h;

	return 0;
}

static int netfs_read(void* impl, void* buf, size_t len) {
	netfs_handle_t* h = (netfs_handle_t*)impl;
	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = (avail < len) ? avail : len;

	memcpy(buf, h->text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int netfs_close(void* impl, struct task* self) {
	(void)self;
	kfree(impl);
	return 0;
}

static const handle_ops_t netfs_ops = {
	.open = netfs_open,
	.read = netfs_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = netfs_close,
};

void netfs_init(void) {
	static const char* const names[NETFS_KINDS] = { "mac", "ip", "gateway", "dns", "link" };

	registry_mkdir("/net");

	for (uint32_t i = 0; i < NIC_MAX && nic_get(i); i++) {
		char path[] = "/net/en0";

		path[7] = (char)('0' + i);
		registry_mkdir(path);

		for (int kind = 0; kind < NETFS_KINDS; kind++) {
			char file[24];

			strcpy(file, path);
			strcat(file, "/");
			strcat(file, names[kind]);

			netfs_files[i][kind] = (netfs_file_t){ .index = i, .kind = (netfs_kind_t)kind };
			registry_add(file, INODE_DVC, &netfs_files[i][kind], &netfs_ops);
		}
	}
}
