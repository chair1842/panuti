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
#include <lwip/tcp.h>
#include <panuti/errno.h>
#include <stddef.h>
#include <string.h>
#include "internal.h"

#define NTCP_MAX 16
#define NTCP_BACKLOG 4
#define NTCP_RING TCP_WND
#define NTCP_CHUNK 512u
#define NTCP_POLL 2

typedef enum {
	NTCP_NEW,
	NTCP_CONNECTING,
	NTCP_CONNECTED,
	NTCP_LISTENING,
	NTCP_CLOSED,
} ntcp_state_t;

typedef enum {
	NTCP_CONNECT,
	NTCP_ANNOUNCE,
	NTCP_DATA,
	NTCP_STATUS,
	NTCP_LISTEN,
	NTCP_FILES,
} ntcp_file_kind_t;

typedef struct ntcp_conn ntcp_conn_t;

typedef struct {
	ntcp_conn_t* conn;
	ntcp_file_kind_t kind;
} ntcp_file_t;

struct ntcp_conn {
	bool used;
	bool active;
	uint32_t refs;
	ntcp_state_t state;
	bool hung;
	bool eof;
	wait_queue_t changed;
	point_t hangup;

	struct tcp_pcb* pcb;

	uint8_t* ring;
	size_t rx_head;
	size_t rx_len;
	uint32_t sent_generation;

	ntcp_conn_t* pending[NTCP_BACKLOG];
	uint32_t pending_count;

	ntcp_file_t files[NTCP_FILES];
};

typedef struct {
	ntcp_conn_t* conn;
	ntcp_file_kind_t kind;
	size_t len;
	size_t pos;
	char text[16];
	ntcp_conn_t* child;
} ntcp_handle_t;

typedef struct {
	ntcp_conn_t* conn;
	uint32_t ip;
	uint16_t port;
} ntcp_addr_args_t;

typedef struct {
	ntcp_conn_t* conn;
	uint16_t len;
} ntcp_recved_args_t;

typedef struct {
	ntcp_conn_t* conn;
	uint16_t len;
	uint8_t data[NTCP_CHUNK];
} ntcp_send_args_t;

static ntcp_conn_t conns[NTCP_MAX];

static const char* const ntcp_names[NTCP_FILES] = {
	"connect", "announce", "data", "status", "listen",
};

static void ntcp_set_state(ntcp_conn_t* c, ntcp_state_t state) {
	uint32_t flags = irq_save_disable();

	c->state = state;
	wait_queue_wake_all(&c->changed);

	irq_restore(flags);
}

static bool ntcp_wait(ntcp_conn_t* c) {
	task_t* self = sched_current();
	wait_entry_t entry;

	if (self->kill_pending) {
		return false;
	}

	wait_entry_init(&entry, self);
	wait_queue_add(&c->changed, &entry);
	task_block(self);
	wait_queue_remove(&c->changed, &entry);

	return !self->kill_pending;
}

static ntcp_conn_t* ntcp_alloc(void) {
	uint32_t flags = irq_save_disable();
	ntcp_conn_t* c = nullptr;

	for (int i = 0; i < NTCP_MAX; i++) {
		if (!conns[i].used) {
			c = &conns[i];
			break;
		}
	}

	if (c) {
		uint8_t* ring = kmalloc(NTCP_RING, 4);

		if (!ring) {
			c = nullptr;
		} else {
			memset(c, 0, sizeof(*c));
			c->used = true;
			c->ring = ring;
			wait_queue_init(&c->changed);
			point_init(&c->hangup, true, false);
		}
	}

	irq_restore(flags);
	return c;
}

static void ntcp_free(ntcp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	kfree(c->ring);
	c->ring = nullptr;
	c->used = false;

	irq_restore(flags);
}

static size_t ntcp_number_text(const ntcp_conn_t* c, char* out) {
	unsigned n = (unsigned)(c - conns);
	size_t len = 0;

	if (n >= 10) {
		out[len++] = (char)('0' + n / 10);
	}

	out[len++] = (char)('0' + n % 10);
	out[len] = '\0';

	return len;
}

static void ntcp_detach(struct tcp_pcb* pcb) {
	tcp_arg(pcb, nullptr);
	tcp_recv(pcb, nullptr);
	tcp_sent(pcb, nullptr);
	tcp_err(pcb, nullptr);
	tcp_poll(pcb, nullptr, 0);
}

static void ntcp_close_pcb(ntcp_conn_t* c) {
	struct tcp_pcb* pcb = c->pcb;
	if (!pcb) {
		return;
	}

	c->pcb = nullptr;

	if (pcb->state == LISTEN) {
		tcp_arg(pcb, nullptr);
		tcp_close(pcb);
		return;
	}

	ntcp_detach(pcb);

	if (tcp_close(pcb) != ERR_OK) {
		tcp_abort(pcb);
	}
}

static void ntcp_drop_pending(ntcp_conn_t* c) {
	for (;;) {
		uint32_t flags = irq_save_disable();
		ntcp_conn_t* child = c->pending_count ? c->pending[--c->pending_count] : nullptr;
		irq_restore(flags);

		if (!child) {
			return;
		}

		ntcp_close_pcb(child);
		ntcp_free(child);
	}
}

static err_t ntcp_on_recv(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t err) {
	ntcp_conn_t* c = arg;
	(void)pcb;
	(void)err;

	uint32_t flags = irq_save_disable();

	if (!p) {
		c->eof = true;
	} else if (p->tot_len > NTCP_RING - c->rx_len) {
		irq_restore(flags);
		return ERR_MEM;
	} else {
		size_t tail = (c->rx_head + c->rx_len) % NTCP_RING;
		size_t first = NTCP_RING - tail;
		if (first > p->tot_len) {
			first = p->tot_len;
		}

		pbuf_copy_partial(p, c->ring + tail, (u16_t)first, 0);
		pbuf_copy_partial(p, c->ring, (u16_t)(p->tot_len - first), (u16_t)first);
		c->rx_len += p->tot_len;
		pbuf_free(p);
	}

	wait_queue_wake_all(&c->changed);
	irq_restore(flags);

	return ERR_OK;
}

static void ntcp_wake_writers(ntcp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	c->sent_generation++;
	wait_queue_wake_all(&c->changed);

	irq_restore(flags);
}

static err_t ntcp_on_sent(void* arg, struct tcp_pcb* pcb, u16_t len) {
	(void)pcb;
	(void)len;

	ntcp_wake_writers(arg);
	return ERR_OK;
}

static err_t ntcp_on_poll(void* arg, struct tcp_pcb* pcb) {
	(void)pcb;

	ntcp_wake_writers(arg);
	return ERR_OK;
}

static void ntcp_on_error(void* arg, err_t err) {
	ntcp_conn_t* c = arg;
	(void)err;

	c->pcb = nullptr;
	ntcp_set_state(c, NTCP_CLOSED);
}

static void ntcp_attach(ntcp_conn_t* c, struct tcp_pcb* pcb) {
	c->pcb = pcb;
	tcp_arg(pcb, c);
	tcp_recv(pcb, ntcp_on_recv);
	tcp_sent(pcb, ntcp_on_sent);
	tcp_err(pcb, ntcp_on_error);
	tcp_poll(pcb, ntcp_on_poll, NTCP_POLL);
}

static err_t ntcp_on_connected(void* arg, struct tcp_pcb* pcb, err_t err) {
	(void)pcb;
	(void)err;

	ntcp_set_state(arg, NTCP_CONNECTED);
	return ERR_OK;
}

static err_t ntcp_on_accept(void* arg, struct tcp_pcb* pcb, err_t err) {
	ntcp_conn_t* listener = arg;

	if (err != ERR_OK || !pcb) {
		return ERR_VAL;
	}

	ntcp_conn_t* child = nullptr;

	if (listener && listener->pending_count < NTCP_BACKLOG) {
		child = ntcp_alloc();
	}

	if (!child) {
		tcp_abort(pcb);
		return ERR_ABRT;
	}

	child->state = NTCP_CONNECTED;
	ntcp_attach(child, pcb);

	uint32_t flags = irq_save_disable();

	listener->pending[listener->pending_count++] = child;
	wait_queue_wake_all(&listener->changed);

	irq_restore(flags);

	return ERR_OK;
}

static void ntcp_do_connect(net_request_t* req, void* data) {
	const ntcp_addr_args_t* a = data;
	ntcp_conn_t* c = a->conn;

	if (!c->hung) {
		struct tcp_pcb* pcb = tcp_new();
		ip_addr_t addr;

		ip4_addr_set_u32(&addr, a->ip);

		if (!pcb) {
			ntcp_set_state(c, NTCP_CLOSED);
		} else {
			ntcp_attach(c, pcb);

			if (tcp_connect(pcb, &addr, a->port, ntcp_on_connected) != ERR_OK) {
				ntcp_close_pcb(c);
				ntcp_set_state(c, NTCP_CLOSED);
			}
		}
	}

	net_request_complete(req, 0);
}

static void ntcp_do_announce(net_request_t* req, void* data) {
	const ntcp_addr_args_t* a = data;
	ntcp_conn_t* c = a->conn;
	struct tcp_pcb* pcb = c->hung ? nullptr : tcp_new();

	if (!pcb || tcp_bind(pcb, IP_ADDR_ANY, a->port) != ERR_OK) {
		if (pcb) {
			tcp_close(pcb);
		}
		
		net_request_complete(req, -1);
		return;
	}

	struct tcp_pcb* listening = tcp_listen(pcb);

	if (!listening) {
		tcp_close(pcb);
		net_request_complete(req, -1);
		return;
	}

	c->pcb = listening;
	tcp_arg(listening, c);
	tcp_accept(listening, ntcp_on_accept);
	ntcp_set_state(c, NTCP_LISTENING);
	net_request_complete(req, 0);
}

static void ntcp_do_recved(net_request_t* req, void* data) {
	const ntcp_recved_args_t* a = data;

	if (a->conn->pcb) {
		tcp_recved(a->conn->pcb, a->len);
	}

	net_request_complete(req, 0);
}

static void ntcp_do_send(net_request_t* req, void* data) {
	const ntcp_send_args_t* a = data;
	struct tcp_pcb* pcb = a->conn->pcb;

	if (!pcb || a->conn->hung) {
		net_request_complete(req, -1);
		return;
	}

	u16_t len = a->len;
	if (len > tcp_sndbuf(pcb)) {
		len = tcp_sndbuf(pcb);
	}

	err_t err = len ? tcp_write(pcb, a->data, len, TCP_WRITE_FLAG_COPY) : ERR_OK;
	if (err == ERR_MEM) {
		len = 0;
	} else if (err != ERR_OK) {
		net_request_complete(req, -1);
		return;
	}

	tcp_output(pcb);
	net_request_complete(req, len);
}

static void ntcp_do_hangup(net_request_t* req, void* data) {
	ntcp_conn_t* c = *(ntcp_conn_t**)data;

	ntcp_close_pcb(c);
	ntcp_drop_pending(c);
	net_request_complete(req, 0);
}

static void ntcp_do_release(net_request_t* req, void* data) {
	ntcp_conn_t* c = *(ntcp_conn_t**)data;

	ntcp_close_pcb(c);
	ntcp_drop_pending(c);
	ntcp_free(c);
	net_request_complete(req, 0);
}

static const handle_ops_t ntcp_file_ops;
static const handle_ops_t ntcp_hangup_ops;

static void ntcp_path(const ntcp_conn_t* c, const char* file, char* out) {
	strcpy(out, "/net/tcp/");
	ntcp_number_text(c, out + strlen(out));

	if (file) {
		strcat(out, "/");
		strcat(out, file);
	}
}

static void ntcp_publish(ntcp_conn_t* c) {
	char path[32];
	uint32_t flags = irq_save_disable();

	ntcp_path(c, nullptr, path);
	registry_mkdir(path);

	for (int kind = 0; kind < NTCP_FILES; kind++) {
		c->files[kind] = (ntcp_file_t){ .conn = c, .kind = (ntcp_file_kind_t)kind };
		ntcp_path(c, ntcp_names[kind], path);
		registry_add(path, INODE_DVC, &c->files[kind], &ntcp_file_ops);
	}

	ntcp_path(c, "hangup", path);
	registry_add(path, INODE_POINT, &c->hangup, &ntcp_hangup_ops);

	c->active = true;
	irq_restore(flags);
}

static void ntcp_unpublish(ntcp_conn_t* c) {
	char path[32];
	char number[4];

	c->active = false;
	ntcp_path(c, nullptr, path);

	inode_t* dir = registry_find(path);

	if (!dir) {
		return;
	}

	for (int kind = 0; kind < NTCP_FILES; kind++) {
		registry_unlink(dir, ntcp_names[kind], strlen(ntcp_names[kind]));
	}

	registry_unlink(dir, "hangup", strlen("hangup"));

	size_t len = ntcp_number_text(c, number);
	registry_unlink(registry_find("/net/tcp"), number, len);
}

static bool ntcp_ref(ntcp_conn_t* c) {
	uint32_t flags = irq_save_disable();
	bool ok = c->used && c->active;

	if (ok) {
		c->refs++;
	}

	irq_restore(flags);
	return ok;
}

static void ntcp_unref(ntcp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (--c->refs == 0) {
		ntcp_unpublish(c);
		c->hung = true;
		net_post(ntcp_do_release, &c, sizeof(c));
	}

	irq_restore(flags);
}

static void ntcp_hangup(ntcp_conn_t* c) {
	uint32_t flags = irq_save_disable();

	if (!c->hung) {
		c->hung = true;
		c->state = NTCP_CLOSED;
		wait_queue_wake_all(&c->changed);
		net_post(ntcp_do_hangup, &c, sizeof(c));
	}

	irq_restore(flags);
}

static bool ntcp_parse(const char* text, bool want_ip, ntcp_addr_args_t* out) {
	if (want_ip) {
		char ip[16];
		size_t n = 0;

		while (*text && *text != ' ' && n < sizeof(ip) - 1) {
			ip[n++] = *text++;
		}
		
		ip[n] = '\0';

		ip4_addr_t addr;

		if (*text++ != ' ' || !ip4addr_aton(ip, &addr)) {
			return false;
		}

		out->ip = ip4_addr_get_u32(&addr);
	}

	uint32_t port = 0;

	while (*text >= '0' && *text <= '9' && port <= 0xFFFF) {
		port = port * 10 + (uint32_t)(*text++ - '0');
	}

	if (*text == '\n') {
		text++;
	}

	out->port = (uint16_t)port;

	return *text == '\0' && port > 0 && port <= 0xFFFF;
}

static int ntcp_write_addr(ntcp_conn_t* c, bool connect, const void* buf, size_t len) {
	char text[32];
	ntcp_addr_args_t args = { .conn = c };

	if (len == 0 || len >= sizeof(text)) {
		return PANUTIERRNO_PLAINERR;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	if (!ntcp_parse(text, connect, &args)) {
		return PANUTIERRNO_PLAINERR;
	}

	uint32_t flags = irq_save_disable();

	if (c->state != NTCP_NEW || c->hung) {
		irq_restore(flags);
		return PANUTIERRNO_PLAINERR;
	}

	c->state = NTCP_CONNECTING;
	irq_restore(flags);

	if (!connect) {
		if (net_call(ntcp_do_announce, &args, sizeof(args)) != 0) {
			ntcp_set_state(c, NTCP_CLOSED);
			return PANUTIERRNO_PLAINERR;
		}
		
		return (int)len;
	}

	if (net_post(ntcp_do_connect, &args, sizeof(args)) != 0) {
		ntcp_set_state(c, NTCP_CLOSED);
		return PANUTIERRNO_PLAINERR;
	}

	flags = irq_save_disable();

	while (c->state == NTCP_CONNECTING) {
		if (!ntcp_wait(c)) {
			break;
		}
	}

	bool connected = c->state == NTCP_CONNECTED;
	irq_restore(flags);

	return connected ? (int)len : (int)PANUTIERRNO_PLAINERR;
}

static int ntcp_read_data(ntcp_conn_t* c, void* buf, size_t len) {
	uint8_t bounce[NTCP_CHUNK];

	if (len == 0) {
		return 0;
	}

	uint32_t flags = irq_save_disable();

	for (;;) {
		if (c->hung || c->state == NTCP_NEW || c->state == NTCP_LISTENING) {
			irq_restore(flags);
			return PANUTIERRNO_PLAINERR;
		}

		if (c->rx_len) {
			break;
		}

		if (c->eof) {
			irq_restore(flags);
			return 0;
		}

		if (c->state == NTCP_CLOSED || !ntcp_wait(c)) {
			irq_restore(flags);
			return PANUTIERRNO_PLAINERR;
		}
	}

	size_t n = c->rx_len < len ? c->rx_len : len;

	if (n > sizeof(bounce)) {
		n = sizeof(bounce);
	}

	for (size_t i = 0; i < n; i++) {
		bounce[i] = c->ring[(c->rx_head + i) % NTCP_RING];
	}

	c->rx_head = (c->rx_head + n) % NTCP_RING;
	c->rx_len -= n;
	irq_restore(flags);

	memcpy(buf, bounce, n);

	ntcp_recved_args_t args = { .conn = c, .len = (uint16_t)n };
	net_post(ntcp_do_recved, &args, sizeof(args));

	return (int)n;
}

static int ntcp_write_data(ntcp_conn_t* c, const void* buf, size_t len) {
	const uint8_t* src = buf;
	size_t done = 0;

	while (done < len) {
		ntcp_send_args_t args = { .conn = c };
		size_t n = len - done;

		if (n > sizeof(args.data)) {
			n = sizeof(args.data);
		}

		args.len = (uint16_t)n;
		memcpy(args.data, src + done, n);

		uint32_t flags = irq_save_disable();
		uint32_t generation = c->sent_generation;
		bool connected = c->state == NTCP_CONNECTED && !c->hung;
		irq_restore(flags);

		if (!connected) {
			break;
		}

		int sent = net_call(ntcp_do_send, &args, sizeof(args));

		if (sent < 0) {
			break;
		}

		done += (size_t)sent;

		if (sent > 0) {
			continue;
		}

		flags = irq_save_disable();

		bool alive = true;

		while (alive && c->sent_generation == generation && c->state == NTCP_CONNECTED) {
			alive = ntcp_wait(c);
		}

		irq_restore(flags);

		if (!alive) {
			break;
		}
	}

	return done || len == 0 ? (int)done : (int)PANUTIERRNO_PLAINERR;
}

static int ntcp_accept(ntcp_handle_t* h) {
	ntcp_conn_t* c = h->conn;
	uint32_t flags = irq_save_disable();

	while (c->state == NTCP_LISTENING && !c->hung && !c->pending_count) {
		if (!ntcp_wait(c)) {
			break;
		}
	}

	if (h->child) {
		irq_restore(flags);
		return 0;
	}

	if (c->state != NTCP_LISTENING || c->hung || !c->pending_count) {
		irq_restore(flags);
		return PANUTIERRNO_PLAINERR;
	}

	ntcp_conn_t* child = c->pending[0];

	c->pending_count--;

	for (uint32_t i = 0; i < c->pending_count; i++) {
		c->pending[i] = c->pending[i + 1];
	}

	child->refs = 1;
	h->child = child;
	h->len = ntcp_number_text(child, h->text);
	ntcp_publish(child);
	irq_restore(flags);

	return 0;
}

static int ntcp_open(void* impl, void** out_impl) {
	const ntcp_file_t* file = impl;
	ntcp_conn_t* c = file->conn;

	if (!ntcp_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	ntcp_handle_t* h = kmalloc(sizeof(*h), alignof(ntcp_handle_t));

	if (!h) {
		ntcp_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));
	h->conn = c;
	h->kind = file->kind;

	if (file->kind == NTCP_STATUS) {
		static const char* const words[] = {
			"closed\n", "connecting\n", "connected\n", "listening\n", "closed\n",
		};
		
		const char* word = c->eof ? "closed\n" : words[c->state];

		strcpy(h->text, word);
		h->len = strlen(word);
	}

	*out_impl = h;
	return 0;
}

static int ntcp_read_text(ntcp_handle_t* h, void* buf, size_t len) {
	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, h->text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int ntcp_read(void* impl, void* buf, size_t len) {
	ntcp_handle_t* h = impl;

	if (!h->conn) {
		return ntcp_read_text(h, buf, len);
	}

	switch (h->kind) {
		case NTCP_DATA:
			return ntcp_read_data(h->conn, buf, len);
		case NTCP_STATUS:
			return ntcp_read_text(h, buf, len);
		case NTCP_LISTEN:
			if (!h->child && ntcp_accept(h) != 0) {
				return PANUTIERRNO_PLAINERR;
			}
			
			return ntcp_read_text(h, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int ntcp_write(void* impl, const void* buf, size_t len) {
	ntcp_handle_t* h = impl;

	if (!h->conn) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	switch (h->kind) {
		case NTCP_CONNECT:
			return ntcp_write_addr(h->conn, true, buf, len);
		case NTCP_ANNOUNCE:
			return ntcp_write_addr(h->conn, false, buf, len);
		case NTCP_DATA:
			return ntcp_write_data(h->conn, buf, len);
		default:
			return PANUTIERRNO_UNSUPPORTEDOP;
	}
}

static int ntcp_close(void* impl, struct task* self) {
	ntcp_handle_t* h = impl;
	(void)self;

	if (h->child) {
		ntcp_unref(h->child);
	}

	if (h->conn) {
		ntcp_unref(h->conn);
	}

	kfree(h);
	return 0;
}

static int ntcp_clone_open(void* impl, void** out_impl) {
	(void)impl;

	ntcp_conn_t* c = ntcp_alloc();

	if (!c) {
		return PANUTIERRNO_PLAINERR;
	}

	ntcp_handle_t* h = kmalloc(sizeof(*h), alignof(ntcp_handle_t));

	if (!h) {
		ntcp_free(c);
		return PANUTIERRNO_PLAINERR;
	}

	memset(h, 0, sizeof(*h));
	c->refs = 1;
	ntcp_publish(c);

	h->child = c;
	h->len = ntcp_number_text(c, h->text);
	*out_impl = h;

	return 0;
}

static const handle_ops_t ntcp_file_ops = {
	.open = ntcp_open,
	.read = ntcp_read,
	.write = ntcp_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = ntcp_close,
};

static const handle_ops_t ntcp_clone_ops = {
	.open = ntcp_clone_open,
	.read = ntcp_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = ntcp_close,
};

static ntcp_conn_t* ntcp_of_point(point_t* pt) {
	return (ntcp_conn_t*)((uint8_t*)pt - offsetof(ntcp_conn_t, hangup));
}

static int ntcp_hangup_open(void* impl, void** out_impl) {
	ntcp_conn_t* c = ntcp_of_point(impl);

	if (!ntcp_ref(c)) {
		return PANUTIERRNO_PLAINERR;
	}

	if (point_ops.open(impl, out_impl) != 0) {
		ntcp_unref(c);
		return PANUTIERRNO_PLAINERR;
	}

	return 0;
}

static int ntcp_hangup_close(void* impl, struct task* self) {
	ntcp_conn_t* c = ntcp_of_point(((point_handle_t*)impl)->pt);
	int ret = point_ops.close(impl, self);

	ntcp_unref(c);
	return ret;
}

static int ntcp_hangup_ready(void* impl) {
	return point_ops.ready(impl);
}

static wait_queue_t* ntcp_hangup_waitq(void* impl) {
	return point_ops.waitq(impl);
}

static int ntcp_hangup_activate(void* impl) {
	point_handle_t* h = impl;
	if (!h || !h->pt) {
		return PANUTIERRNO_PLAINERR;
	}

	ntcp_hangup(ntcp_of_point(h->pt));
	point_fire(h->pt);

	return PANUTIERRNO_PLAINSUCCESS;
}

static const handle_ops_t ntcp_hangup_ops = {
	.open = ntcp_hangup_open,
	.activate = ntcp_hangup_activate,
	.ready = ntcp_hangup_ready,
	.waitq = ntcp_hangup_waitq,
	.close = ntcp_hangup_close,
};

void net_tcp_init(void) {
	registry_mkdir("/net/tcp");
	registry_add("/net/tcp/clone", INODE_DVC, nullptr, &ntcp_clone_ops);
}
