/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/handle.h>
#include <kernel/handle/point.h>
#include <kernel/handle/registry.h>
#include <kernel/irq.h>
#include <kernel/memman/slab.h>
#include <kernel/net.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <lwip/ip4.h>
#include <lwip/ip4_addr.h>
#include <lwip/pbuf.h>
#include <lwip/raw.h>
#include <panuti/errno.h>
#include <stddef.h>
#include <string.h>
#include "internal.h"

#define NIP_MAX 16
#define NIP_QUEUE 8
#define NIP_PAYLOAD 1480u

typedef enum {
	NIP_CONNECT,
	NIP_DATA,
	NIP_STATUS,
	NIP_FILES,
} nip_file_kind_t;

typedef struct nip_conn nip_conn_t;

typedef struct {
	nip_conn_t* conn;
	nip_file_kind_t kind;
} nip_file_t;

typedef struct {
	uint16_t len;
	uint8_t data[];
} nip_datagram_t;

struct nip_conn {
	bool used;
	bool active;
	bool connecting;
	bool connected;
	bool hung;
	uint32_t refs;
	wait_queue_t changed;
	point_t hangup;

	struct raw_pcb* pcb;
	ip_addr_t remote;
	bool has_remote;

	nip_datagram_t* queue[NIP_QUEUE];
	uint32_t head;
	uint32_t count;

	nip_file_t files[NIP_FILES];
};

typedef struct {
	nip_conn_t* conn;
	nip_file_kind_t kind;
	size_t len;
	size_t pos;
	char text[16];
	nip_conn_t* child;
} nip_handle_t;

typedef struct {
	nip_conn_t* conn;
	uint8_t proto;
	uint32_t ip;
	bool has_remote;
} nip_connect_args_t;

typedef struct {
	nip_conn_t* conn;
	uint16_t len;
	uint8_t data[NIP_PAYLOAD];
} nip_send_args_t;

static nip_conn_t conns[NIP_MAX];

static const char* const nip_names[NIP_FILES] = { "connect", "data", "status" };

static size_t nip_number_text(const nip_conn_t* c, char* out) {
	unsigned n = (unsigned)(c - conns);
	size_t len = 0;

	if (n >= 10) {
		out[len++] = (char)('0' + n / 10);
	}

	out[len++] = (char)('0' + n % 10);
	out[len] = '\0';

	return len;
}

static u8_t nip_on_recv(void* arg, struct raw_pcb* pcb, struct pbuf* p, const ip_addr_t* addr) {
	nip_conn_t* c = arg;
	(void)pcb;
	(void)addr;

	struct ip_hdr* iphdr = p->payload;
	u16_t header = IPH_HL_BYTES(iphdr);
	if (header < IP_HLEN || header >= p->tot_len) {
		return 0;
	}

	uint16_t len = (uint16_t)(p->tot_len - header);
	uint32_t flags = irq_save_disable();

	if (c->count < NIP_QUEUE) {
		nip_datagram_t* d = kmalloc(sizeof(*d) + len, 4);

		if (d) {
			d->len = len;
			pbuf_copy_partial(p, d->data, len, header);
			c->queue[(c->head + c->count) % NIP_QUEUE] = d;
			c->count++;
			wait_queue_wake_all(&c->changed);
		}
	}

	irq_restore(flags);

	return 0;
}

static void nip_remove_pcb(nip_conn_t* c) {
	if (c->pcb) {
		raw_remove(c->pcb);
		c->pcb = nullptr;
	}
}

static void nip_do_connect(net_request_t* req, void* data) {
	const nip_connect_args_t* a = data;
	nip_conn_t* c = a->conn;
	struct raw_pcb* pcb = c->hung ? nullptr : raw_new(a->proto);
	ip_addr_t addr;

	ip4_addr_set_u32(&addr, a->ip);

	if (!pcb || raw_bind(pcb, IP_ADDR_ANY) != ERR_OK || (a->has_remote && raw_connect(pcb, &addr) != ERR_OK)) {
		if (pcb) {
			raw_remove(pcb);
		}

		net_request_complete(req, -1);
		return;
	}

	c->pcb = pcb;
	c->remote = addr;
	c->has_remote = a->has_remote;
	raw_recv(pcb, nip_on_recv, c);
	net_request_complete(req, 0);
}

static void nip_do_send(net_request_t* req, void* data) {
	const nip_send_args_t* a = data;
	nip_conn_t* c = a->conn;

	if (!c->pcb || !c->has_remote || c->hung) {
		net_request_complete(req, -1);
		return;
	}

	struct pbuf* p = pbuf_alloc(PBUF_IP, a->len, PBUF_RAM);
	if (!p) {
		net_request_complete(req, -1);
		return;
	}

	if (a->len) {
		pbuf_take(p, a->data, a->len);
	}

	err_t err = raw_sendto(c->pcb, p, &c->remote);

	pbuf_free(p);
	net_request_complete(req, err == ERR_OK ? 0 : -1);
}

static void nip_do_hangup(net_request_t* req, void* data) {
	nip_remove_pcb(*(nip_conn_t**)data);
	net_request_complete(req, 0);
}

static void nip_do_release(net_request_t* req, void* data) {
	nip_conn_t* c = *(nip_conn_t**)data;
	nip_remove_pcb(c);

	uint32_t flags = irq_save_disable();

	while (c->count) {
		kfree(c->queue[c->head]);
		c->head = (c->head + 1) % NIP_QUEUE;
		c->count--;
	}

	c->used = false;
	irq_restore(flags);

	net_request_complete(req, 0);
}

static const handle_ops_t nip_file_ops;
static const handle_ops_t nip_hangup_ops;

static void nip_path(const nip_conn_t* c, const char* file, char* out) {
	strcpy(out, "/net/ip/");
	nip_number_text(c, out + strlen(out));

	if (file) {
		strcat(out, "/");
		strcat(out, file);
	}
}

static void nip_publish(nip_conn_t* c) {
	char path[32];
	uint32_t flags = irq_save_disable();

	nip_path(c, nullptr, path);
	registry_mkdir(path);

	for (int kind = 0; kind < NIP_FILES; kind++) {
		c->files[kind] = (nip_file_t){ .conn = c, .kind = (nip_file_kind_t)kind };
		nip_path(c, nip_names[kind], path);
		registry_add(path, INODE_DVC, &c->files[kind], &nip_file_ops);
	}

	nip_path(c, "hangup", path);
	registry_add(path, INODE_POINT, &c->hangup, &nip_hangup_ops);

	c->active = true;
	irq_restore(flags);
}

static void nip_unpublish(nip_conn_t* c) {
	char path[32];
	char number[4];

	c->active = false;
	nip_path(c, nullptr, path);

	inode_t* dir = registry_find(path);

	if (!dir) {
		return;
	}

	for (int kind = 0; kind < NIP_FILES; kind++) {
		registry_unlink(dir, nip_names[kind], strlen(nip_names[kind]));
	}

	registry_unlink(dir, "hangup", strlen("hangup"));

	size_t len = nip_number_text(c, number);
	registry_unlink(registry_find("/net/ip"), number, len);
}

static bool nip_ref(nip_conn_t* c) {
	uint32_t flags = irq_save_disable();
	bool ok = c->used && c->active;
	if (ok) {
		c->refs++;
	}

	irq_restore(flags);
	return ok;
}

static void nip_unref(nip_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (--c->refs == 0) {
		nip_unpublish(c);
		c->hung = true;
		net_post(nip_do_release, &c, sizeof(c));
	}

	irq_restore(flags);
}

static void nip_hangup(nip_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (!c->hung) {
		c->hung = true;
		wait_queue_wake_all(&c->changed);
		net_post(nip_do_hangup, &c, sizeof(c));
	}

	irq_restore(flags);
}

static bool nip_proto(const char* text, size_t len, uint8_t* out) {
	static const struct {
		const char* name;
		uint8_t proto;
	} names[] = {
		{ "icmp", 1 },
		{ "igmp", 2 },
		{ "tcp", 6 },
		{ "udp", 17 },
		{ "udplite", 136 },
	};

	if (len == 0) {
		return false;
	}

	if (text[0] >= '0' && text[0] <= '9') {
		unsigned value = 0;

		for (size_t i = 0; i < len; i++) {
			if (text[i] < '0' || text[i] > '9') {
				return false;
			}

			value = value * 10 + (unsigned)(text[i] - '0');

			if (value > 255) {
				return false;
			}
		}

		*out = (uint8_t)value;
		return true;
	}

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strlen(names[i].name) == len && memcmp(names[i].name, text, len) == 0) {
			*out = names[i].proto;
			return true;
		}
	}

	return false;
}

static bool nip_parse(const char* text, nip_connect_args_t* out) {
	while (*text == ' ' || *text == '\t') {
		text++;
	}

	const char* start = text;

	while (*text && *text != ' ' && *text != '\t' && *text != '\n') {
		text++;
	}

	if (!nip_proto(start, (size_t)(text - start), &out->proto)) {
		return false;
	}

	out->has_remote = false;

	while (*text == ' ' || *text == '\t') {
		text++;
	}

	if (*text && *text != '\n') {
		char ip[16];
		size_t n = 0;

		while (*text && *text != ' ' && *text != '\t' && *text != '\n' && n < sizeof(ip) - 1) {
			ip[n++] = *text++;
		}

		ip[n] = '\0';

		if (*text && *text != ' ' && *text != '\t' && *text != '\n') {
			return false;
		}

		ip4_addr_t addr;

		if (!ip4addr_aton(ip, &addr)) {
			return false;
		}

		out->ip = ip4_addr_get_u32(&addr);
		out->has_remote = true;

		while (*text == ' ' || *text == '\t') {
			text++;
		}
	}

	if (*text == '\n') {
		text++;
	}

	return *text == '\0';
}

static int nip_write_connect(nip_conn_t* c, const void* buf, size_t len) {
	char text[40];
	nip_connect_args_t args = { .conn = c };

	if (len == 0 || len >= sizeof(text)) {
		return PANUTIERRNO_PLAINERR;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	if (!nip_parse(text, &args)) {
		return PANUTIERRNO_PLAINERR;
	}

	uint32_t flags = irq_save_disable();

	if (c->connecting || c->connected || c->hung) {
		irq_restore(flags);
		return PANUTIERRNO_PLAINERR;
	}

	c->connecting = true;
	irq_restore(flags);

	bool ok = net_call(nip_do_connect, &args, sizeof(args)) == 0;

	flags = irq_save_disable();
	c->connecting = false;
	c->connected = ok;
	irq_restore(flags);

	return ok ? (int)len : (int)PANUTIERRNO_PLAINERR;
}

static int nip_read_data(nip_conn_t* c, void* buf, size_t len) {
	uint32_t flags = irq_save_disable();
	task_t* self = sched_current();

	while (c->connected && !c->hung && !c->count && !self->kill_pending) {
		wait_entry_t entry;

		wait_entry_init(&entry, self);
		wait_queue_add(&c->changed, &entry);
		task_block(self);
		wait_queue_remove(&c->changed, &entry);
	}

	if (!c->connected || c->hung || !c->count || self->kill_pending) {
		irq_restore(flags);
		return PANUTIERRNO_PLAINERR;
	}

	nip_datagram_t* d = c->queue[c->head];

	c->head = (c->head + 1) % NIP_QUEUE;
	c->count--;
	irq_restore(flags);

	size_t n = d->len < len ? d->len : len;

	memcpy(buf, d->data, n);

	flags = irq_save_disable();
	kfree(d);
	irq_restore(flags);

	return (int)n;
}

static int nip_write_data(nip_conn_t* c, const void* buf, size_t len) {
	if (!c->connected || !c->has_remote || c->hung || len > NIP_PAYLOAD) {
		return PANUTIERRNO_PLAINERR;
	}

	nip_send_args_t args = { .conn = c, .len = (uint16_t)len };

	memcpy(args.data, buf, len);

	if (net_call(nip_do_send, &args, sizeof(args)) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	return (int)len;
}

static int nip_open(void* impl, void** out_impl) {
	const nip_file_t* file = impl;
	nip_conn_t* c = file->conn;

	if (!nip_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	nip_handle_t* h = kmalloc(sizeof(*h), alignof(nip_handle_t));
	if (!h) {
		nip_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));
	h->conn = c;
	h->kind = file->kind;

	if (file->kind == NIP_STATUS) {
		const char* word = c->connected && !c->hung ? "connected\n" : "closed\n";
		strcpy(h->text, word);
		h->len = strlen(word);
	}

	*out_impl = h;
	return 0;
}

static int nip_read_text(nip_handle_t* h, void* buf, size_t len) {
	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, h->text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int nip_read(void* impl, void* buf, size_t len) {
	nip_handle_t* h = impl;
	if (!h->conn) {
		return nip_read_text(h, buf, len);
	}

	switch (h->kind) {
		case NIP_DATA:
			return nip_read_data(h->conn, buf, len);
		case NIP_STATUS:
			return nip_read_text(h, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int nip_write(void* impl, const void* buf, size_t len) {
	nip_handle_t* h = impl;
	if (!h->conn) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	switch (h->kind) {
		case NIP_CONNECT:
			return nip_write_connect(h->conn, buf, len);
		case NIP_DATA:
			return nip_write_data(h->conn, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int nip_close(void* impl, struct task* self) {
	nip_handle_t* h = impl;
	(void)self;

	if (h->child) {
		nip_unref(h->child);
	}

	if (h->conn) {
		nip_unref(h->conn);
	}

	kfree(h);
	return 0;
}

static int nip_clone_open(void* impl, void** out_impl) {
	(void)impl;

	nip_handle_t* h = kmalloc(sizeof(*h), alignof(nip_handle_t));
	if (!h) {
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));

	uint32_t flags = irq_save_disable();
	nip_conn_t* c = nullptr;

	for (int i = 0; i < NIP_MAX; i++) {
		if (!conns[i].used) {
			c = &conns[i];
			break;
		}
	}

	if (!c) {
		irq_restore(flags);
		kfree(h);
		return PANUTIERRNO_PLAINERR;
	}

	memset(c, 0, sizeof(*c));
	c->used = true;
	c->refs = 1;
	wait_queue_init(&c->changed);
	point_init(&c->hangup, true, false);
	nip_publish(c);
	irq_restore(flags);

	h->child = c;
	h->len = nip_number_text(c, h->text);
	*out_impl = h;

	return 0;
}

static const handle_ops_t nip_file_ops = {
	.open = nip_open,
	.read = nip_read,
	.write = nip_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = nip_close,
};

static const handle_ops_t nip_clone_ops = {
	.open = nip_clone_open,
	.read = nip_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = nip_close,
};

static nip_conn_t* nip_of_point(point_t* pt) {
	return (nip_conn_t*)((uint8_t*)pt - offsetof(nip_conn_t, hangup));
}

static int nip_hangup_open(void* impl, void** out_impl) {
	nip_conn_t* c = nip_of_point(impl);

	if (!nip_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	if (point_ops.open(impl, out_impl) != 0) {
		nip_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	return 0;
}

static int nip_hangup_close(void* impl, struct task* self) {
	nip_conn_t* c = nip_of_point(((point_handle_t*)impl)->pt);
	int ret = point_ops.close(impl, self);

	nip_unref(c);
	return ret;
}

static int nip_hangup_ready(void* impl) {
	return point_ops.ready(impl);
}

static wait_queue_t* nip_hangup_waitq(void* impl) {
	return point_ops.waitq(impl);
}

static int nip_hangup_activate(void* impl) {
	point_handle_t* h = impl;
	if (!h || !h->pt) {
		return PANUTIERRNO_PLAINERR;
	}

	nip_hangup(nip_of_point(h->pt));
	point_fire(h->pt);

	return PANUTIERRNO_PLAINSUCCESS;
}

static const handle_ops_t nip_hangup_ops = {
	.open = nip_hangup_open,
	.activate = nip_hangup_activate,
	.ready = nip_hangup_ready,
	.waitq = nip_hangup_waitq,
	.close = nip_hangup_close,
};

void net_ip_init(void) {
	registry_mkdir("/net/ip");
	registry_add("/net/ip/clone", INODE_DVC, nullptr, &nip_clone_ops);
}
