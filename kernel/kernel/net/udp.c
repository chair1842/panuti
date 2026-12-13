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
#include <lwip/ip4_addr.h>
#include <lwip/pbuf.h>
#include <lwip/udp.h>
#include <panuti/errno.h>
#include <stddef.h>
#include <string.h>
#include "internal.h"

#define NUDP_MAX 16
#define NUDP_QUEUE 8
#define NUDP_PAYLOAD 1472u

typedef enum {
	NUDP_CONNECT,
	NUDP_DATA,
	NUDP_STATUS,
	NUDP_FILES,
} nudp_file_kind_t;

typedef struct nudp_conn nudp_conn_t;

typedef struct {
	nudp_conn_t* conn;
	nudp_file_kind_t kind;
} nudp_file_t;

typedef struct {
	uint16_t len;
	uint8_t data[];
} nudp_datagram_t;

struct nudp_conn {
	bool used;
	bool active;
	bool connecting;
	bool connected;
	bool hung;
	uint32_t refs;
	wait_queue_t changed;
	point_t hangup;

	struct udp_pcb* pcb;

	nudp_datagram_t* queue[NUDP_QUEUE];
	uint32_t head;
	uint32_t count;

	nudp_file_t files[NUDP_FILES];
};

typedef struct {
	nudp_conn_t* conn;
	nudp_file_kind_t kind;
	size_t len;
	size_t pos;
	char text[16];
	nudp_conn_t* child;
} nudp_handle_t;

typedef struct {
	nudp_conn_t* conn;
	uint32_t ip;
	uint16_t port;
} nudp_connect_args_t;

typedef struct {
	nudp_conn_t* conn;
	uint16_t len;
	uint8_t data[NUDP_PAYLOAD];
} nudp_send_args_t;

static nudp_conn_t conns[NUDP_MAX];

static const char* const nudp_names[NUDP_FILES] = { "connect", "data", "status" };

static size_t nudp_number_text(const nudp_conn_t* c, char* out) {
	unsigned n = (unsigned)(c - conns);
	size_t len = 0;

	if (n >= 10) {
		out[len++] = (char)('0' + n / 10);
	}

	out[len++] = (char)('0' + n % 10);
	out[len] = '\0';

	return len;
}

static void nudp_on_recv(void* arg, struct udp_pcb* pcb, struct pbuf* p, const ip_addr_t* addr, u16_t port) {
	nudp_conn_t* c = arg;
	(void)pcb;
	(void)addr;
	(void)port;

	uint32_t flags = irq_save_disable();

	if (c->count < NUDP_QUEUE) {
		nudp_datagram_t* d = kmalloc(sizeof(*d) + p->tot_len, 4);

		if (d) {
			d->len = p->tot_len;
			pbuf_copy_partial(p, d->data, p->tot_len, 0);
			c->queue[(c->head + c->count) % NUDP_QUEUE] = d;
			c->count++;
			wait_queue_wake_all(&c->changed);
		}
	}

	irq_restore(flags);
	pbuf_free(p);
}

static void nudp_remove_pcb(nudp_conn_t* c) {
	if (c->pcb) {
		udp_remove(c->pcb);
		c->pcb = nullptr;
	}
}

static void nudp_do_connect(net_request_t* req, void* data) {
	const nudp_connect_args_t* a = data;
	nudp_conn_t* c = a->conn;
	struct udp_pcb* pcb = c->hung ? nullptr : udp_new();
	ip_addr_t addr;

	ip4_addr_set_u32(&addr, a->ip);

	if (!pcb || udp_connect(pcb, &addr, a->port) != ERR_OK) {
		if (pcb) {
			udp_remove(pcb);
		}
		
		net_request_complete(req, -1);
		return;
	}

	c->pcb = pcb;
	udp_recv(pcb, nudp_on_recv, c);
	net_request_complete(req, 0);
}

static void nudp_do_send(net_request_t* req, void* data) {
	const nudp_send_args_t* a = data;
	nudp_conn_t* c = a->conn;

	if (!c->pcb || c->hung) {
		net_request_complete(req, -1);
		return;
	}

	struct pbuf* p = pbuf_alloc(PBUF_TRANSPORT, a->len, PBUF_RAM);
	if (!p) {
		net_request_complete(req, -1);
		return;
	}

	if (a->len) {
		pbuf_take(p, a->data, a->len);
	}

	err_t err = udp_send(c->pcb, p);

	pbuf_free(p);
	net_request_complete(req, err == ERR_OK ? 0 : -1);
}

static void nudp_do_hangup(net_request_t* req, void* data) {
	nudp_remove_pcb(*(nudp_conn_t**)data);
	net_request_complete(req, 0);
}

static void nudp_do_release(net_request_t* req, void* data) {
	nudp_conn_t* c = *(nudp_conn_t**)data;

	nudp_remove_pcb(c);

	uint32_t flags = irq_save_disable();

	while (c->count) {
		kfree(c->queue[c->head]);
		c->head = (c->head + 1) % NUDP_QUEUE;
		c->count--;
	}

	c->used = false;
	irq_restore(flags);

	net_request_complete(req, 0);
}

static const handle_ops_t nudp_file_ops;
static const handle_ops_t nudp_hangup_ops;

static void nudp_path(const nudp_conn_t* c, const char* file, char* out) {
	strcpy(out, "/net/udp/");
	nudp_number_text(c, out + strlen(out));

	if (file) {
		strcat(out, "/");
		strcat(out, file);
	}
}

static void nudp_publish(nudp_conn_t* c) {
	char path[32];

	nudp_path(c, nullptr, path);
	registry_mkdir(path);

	for (int kind = 0; kind < NUDP_FILES; kind++) {
		c->files[kind] = (nudp_file_t){ .conn = c, .kind = (nudp_file_kind_t)kind };
		nudp_path(c, nudp_names[kind], path);
		registry_add(path, INODE_DVC, &c->files[kind], &nudp_file_ops);
	}

	nudp_path(c, "hangup", path);
	registry_add(path, INODE_POINT, &c->hangup, &nudp_hangup_ops);

	c->active = true;
}

static void nudp_unpublish(nudp_conn_t* c) {
	char path[32];
	char number[4];

	c->active = false;
	nudp_path(c, nullptr, path);

	inode_t* dir = registry_find(path);
	if (!dir) {
		return;
	}

	for (int kind = 0; kind < NUDP_FILES; kind++) {
		registry_unlink(dir, nudp_names[kind], strlen(nudp_names[kind]));
	}

	registry_unlink(dir, "hangup", strlen("hangup"));

	size_t len = nudp_number_text(c, number);
	registry_unlink(registry_find("/net/udp"), number, len);
}

static bool nudp_ref(nudp_conn_t* c) {
	uint32_t flags = irq_save_disable();
	bool ok = c->used && c->active;
	if (ok) {
		c->refs++;
	}

	irq_restore(flags);
	return ok;
}

static void nudp_unref(nudp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (--c->refs == 0) {
		nudp_unpublish(c);
		c->hung = true;
		net_post(nudp_do_release, &c, sizeof(c));
	}

	irq_restore(flags);
}

static void nudp_hangup(nudp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (!c->hung) {
		c->hung = true;
		wait_queue_wake_all(&c->changed);
		net_post(nudp_do_hangup, &c, sizeof(c));
	}

	irq_restore(flags);
}

static bool nudp_parse(const char* text, nudp_connect_args_t* out) {
	char ip[16];
	size_t n = 0;
	ip4_addr_t addr;

	while (*text && *text != ' ' && n < sizeof(ip) - 1) {
		ip[n++] = *text++;
	}
	
	ip[n] = '\0';

	if (*text++ != ' ' || !ip4addr_aton(ip, &addr)) {
		return false;
	}

	uint32_t port = 0;

	while (*text >= '0' && *text <= '9' && port <= 0xFFFF) {
		port = port * 10 + (uint32_t)(*text++ - '0');
	}

	if (*text == '\n') {
		text++;
	}

	out->ip = ip4_addr_get_u32(&addr);
	out->port = (uint16_t)port;

	return *text == '\0' && port > 0 && port <= 0xFFFF;
}

static int nudp_write_connect(nudp_conn_t* c, const void* buf, size_t len) {
	char text[32];
	nudp_connect_args_t args = { .conn = c };

	if (len == 0 || len >= sizeof(text)) {
		return PANUTIERRNO_PLAINERR;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	if (!nudp_parse(text, &args)) {
		return PANUTIERRNO_PLAINERR;
	}

	uint32_t flags = irq_save_disable();

	if (c->connecting || c->connected || c->hung) {
		irq_restore(flags);
		return PANUTIERRNO_PLAINERR;
	}

	c->connecting = true;
	irq_restore(flags);

	bool ok = net_call(nudp_do_connect, &args, sizeof(args)) == 0;

	flags = irq_save_disable();
	c->connecting = false;
	c->connected = ok;
	irq_restore(flags);

	return ok ? (int)len : (int)PANUTIERRNO_PLAINERR;
}

static int nudp_read_data(nudp_conn_t* c, void* buf, size_t len) {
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

	nudp_datagram_t* d = c->queue[c->head];

	c->head = (c->head + 1) % NUDP_QUEUE;
	c->count--;
	irq_restore(flags);

	size_t n = d->len < len ? d->len : len;

	memcpy(buf, d->data, n);

	flags = irq_save_disable();
	kfree(d);
	irq_restore(flags);

	return (int)n;
}

static int nudp_write_data(nudp_conn_t* c, const void* buf, size_t len) {
	if (!c->connected || c->hung || len > NUDP_PAYLOAD) {
		return PANUTIERRNO_PLAINERR;
	}

	nudp_send_args_t args = { .conn = c, .len = (uint16_t)len };

	memcpy(args.data, buf, len);

	if (net_call(nudp_do_send, &args, sizeof(args)) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	return (int)len;
}

static int nudp_open(void* impl, void** out_impl) {
	const nudp_file_t* file = impl;
	nudp_conn_t* c = file->conn;

	if (!nudp_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	nudp_handle_t* h = kmalloc(sizeof(*h), alignof(nudp_handle_t));
	if (!h) {
		nudp_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));
	h->conn = c;
	h->kind = file->kind;

	if (file->kind == NUDP_STATUS) {
		const char* word = c->connected && !c->hung ? "connected\n" : "closed\n";
		strcpy(h->text, word);
		h->len = strlen(word);
	}

	*out_impl = h;
	return 0;
}

static int nudp_read_text(nudp_handle_t* h, void* buf, size_t len) {
	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, h->text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int nudp_read(void* impl, void* buf, size_t len) {
	nudp_handle_t* h = impl;
	if (!h->conn) {
		return nudp_read_text(h, buf, len);
	}

	switch (h->kind) {
		case NUDP_DATA:
			return nudp_read_data(h->conn, buf, len);
		case NUDP_STATUS:
			return nudp_read_text(h, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int nudp_write(void* impl, const void* buf, size_t len) {
	nudp_handle_t* h = impl;
	if (!h->conn) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	switch (h->kind) {
		case NUDP_CONNECT:
			return nudp_write_connect(h->conn, buf, len);
		case NUDP_DATA:
			return nudp_write_data(h->conn, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int nudp_ready(void* impl) {
	nudp_handle_t* h = impl;
	if (!h->conn || h->kind != NUDP_DATA) {
		return -1;
	}

	nudp_conn_t* c = h->conn;
	uint32_t flags = irq_save_disable();
	int ready = c->count || c->hung || !c->connected;

	irq_restore(flags);
	return ready;
}

static wait_queue_t* nudp_waitq(void* impl) {
	nudp_handle_t* h = impl;
	if (!h->conn || h->kind != NUDP_DATA) {
		return nullptr;
	}

	return &h->conn->changed;
}

static int nudp_close(void* impl, struct task* self) {
	nudp_handle_t* h = impl;
	(void)self;

	if (h->child) {
		nudp_unref(h->child);
	}

	if (h->conn) {
		nudp_unref(h->conn);
	}

	kfree(h);
	return 0;
}

static int nudp_clone_open(void* impl, void** out_impl) {
	(void)impl;

	nudp_handle_t* h = kmalloc(sizeof(*h), alignof(nudp_handle_t));
	if (!h) {
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));

	uint32_t flags = irq_save_disable();
	nudp_conn_t* c = nullptr;

	for (int i = 0; i < NUDP_MAX; i++) {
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
	nudp_publish(c);
	irq_restore(flags);

	h->child = c;
	h->len = nudp_number_text(c, h->text);
	*out_impl = h;

	return 0;
}

static const handle_ops_t nudp_file_ops = {
	.open = nudp_open,
	.read = nudp_read,
	.write = nudp_write,
	.activate = op_not_supported_act,
	.ready = nudp_ready,
	.waitq = nudp_waitq,
	.seek = op_seek_ignore,
	.close = nudp_close,
};

static const handle_ops_t nudp_clone_ops = {
	.open = nudp_clone_open,
	.read = nudp_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = nudp_close,
};

static nudp_conn_t* nudp_of_point(point_t* pt) {
	return (nudp_conn_t*)((uint8_t*)pt - offsetof(nudp_conn_t, hangup));
}

static int nudp_hangup_open(void* impl, void** out_impl) {
	nudp_conn_t* c = nudp_of_point(impl);

	if (!nudp_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	if (point_ops.open(impl, out_impl) != 0) {
		nudp_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	return 0;
}

static int nudp_hangup_close(void* impl, struct task* self) {
	nudp_conn_t* c = nudp_of_point(((point_handle_t*)impl)->pt);
	int ret = point_ops.close(impl, self);

	nudp_unref(c);
	return ret;
}

static int nudp_hangup_ready(void* impl) {
	return point_ops.ready(impl);
}

static wait_queue_t* nudp_hangup_waitq(void* impl) {
	return point_ops.waitq(impl);
}

static int nudp_hangup_activate(void* impl) {
	point_handle_t* h = impl;
	if (!h || !h->pt) {
		return PANUTIERRNO_PLAINERR;
	}

	nudp_hangup(nudp_of_point(h->pt));
	point_fire(h->pt);

	return PANUTIERRNO_PLAINSUCCESS;
}

static const handle_ops_t nudp_hangup_ops = {
	.open = nudp_hangup_open,
	.activate = nudp_hangup_activate,
	.ready = nudp_hangup_ready,
	.waitq = nudp_hangup_waitq,
	.close = nudp_hangup_close,
};

void net_udp_init(void) {
	registry_mkdir("/net/udp");
	registry_add("/net/udp/clone", INODE_DVC, nullptr, &nudp_clone_ops);
}
