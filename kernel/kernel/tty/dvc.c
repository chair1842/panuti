/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <stddef.h>
#include <string.h>

#include "tty_internal.h"

// clone node section

typedef struct tty_clone_handle {
	tty_t* tty;
	size_t off;
} tty_clone_handle_t;

static int tty_clone_open(void* impl, void** out_impl) {
	(void)impl;

	tty_t* tty = tty_create();
	if (!tty) {
		return -1;
	}

	tty_clone_handle_t* h = kmalloc(sizeof(*h), alignof(tty_clone_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->off = 0;
	*out_impl = h;

	return 0;
}

static int tty_clone_read(void* impl, void* buf, size_t len) {
	tty_clone_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	char text[16];
	size_t total = tty_number_text(h->tty->tty_no, text, sizeof(text));

	if (h->off >= total) {
		return 0;
	}

	size_t avail = total - h->off;
	size_t n = avail < len ? avail : len;

	memcpy(buf, text + h->off, n);
	h->off += n;

	return (int)n;
}

static int tty_clone_close(void* impl, struct task* self) {
	(void)self;

	tty_clone_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);

	return 0;
}

static const handle_ops_t tty_clone_ops = {
	.open = tty_clone_open,
	.read = tty_clone_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.close = tty_clone_close,
};

void tty_clone_init(void) {
	registry_add("/tty/clone", INODE_DVC, nullptr, &tty_clone_ops);
}

// tty node section

static int tty_node_open(void* impl, void** out_impl) {
	tty_t* tty = impl;

	if (!tty_ref(tty)) {
		return -1;
	}

	*out_impl = tty;

	return 0;
}

static int tty_node_close(void* impl, struct task* self) {
	(void)self;

	tty_unref(impl);

	return 0;
}

const handle_ops_t tty_node_ops = {
	.open = tty_node_open,
	.read = op_not_supported_rw,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.resize = op_not_supported_resize,
	.seek = op_not_supported_seek,
	.close = tty_node_close,
};

// in & out node secton

typedef struct tty_path_handle {
	tty_t* tty;
	size_t pos;
} tty_path_handle_t;

static char* tty_path_field(tty_t* tty, bool out) {
	return out ? tty->out_path : tty->in_path;
}

static int tty_path_open(tty_t* tty, void** out_impl) {
	if (!tty_ref(tty)) {
		return -1;
	}

	tty_path_handle_t* h = kmalloc(sizeof(*h), alignof(tty_path_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->pos = 0;
	*out_impl = h;

	return 0;
}

static int tty_path_read(void* impl, void* buf, size_t len, bool out) {
	tty_path_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	const char* path = tty_path_field(h->tty, out);
	size_t total = strnlen(path, REG_MAX_NAME_LEN);

	if (h->pos >= total) {
		return 0;
	}

	size_t avail = total - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, path + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int tty_path_write(void* impl, const void* buf, size_t len, bool out) {
	tty_path_handle_t* h = impl;
	if (!h || len >= REG_MAX_NAME_LEN) {
		return -1;
	}

	char* path = tty_path_field(h->tty, out);
	memcpy(path, buf, len);
	path[len] = '\0';

	h->pos = 0;

	return (int)len;
}

static int tty_path_close(void* impl, struct task* self) {
	(void)self;

	tty_path_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);

	return 0;
}

static int tty_in_open(void* impl, void** out_impl) {
	return tty_path_open(impl, out_impl);
}

static int tty_in_read(void* impl, void* buf, size_t len) {
	return tty_path_read(impl, buf, len, false);
}

static int tty_in_write(void* impl, const void* buf, size_t len) {
	return tty_path_write(impl, buf, len, false);
}

static int tty_out_open(void* impl, void** out_impl) {
	return tty_path_open(impl, out_impl);
}

static int tty_out_read(void* impl, void* buf, size_t len) {
	return tty_path_read(impl, buf, len, true);
}

static int tty_out_write(void* impl, const void* buf, size_t len) {
	return tty_path_write(impl, buf, len, true);
}

const handle_ops_t tty_in_ops = {
	.open = tty_in_open,
	.read = tty_in_read,
	.write = tty_in_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_path_close,
};

const handle_ops_t tty_out_ops = {
	.open = tty_out_open,
	.read = tty_out_read,
	.write = tty_out_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_path_close,
};