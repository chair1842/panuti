/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <stddef.h>
#include <string.h>

#include "tty_internal.h"

typedef struct tty_clone_handle {
	tty_t* tty;
	size_t off;
} tty_clone_handle_t;

static int tty_clone_open(void* impl, void** out_impl) {
	(void)impl;

	tty_clone_handle_t* h = kmalloc(sizeof(*h), alignof(tty_clone_handle_t));
	if (!h) {
		return -1;
	}

	h->tty = nullptr;
	h->off = 0;
	*out_impl = h;

	return 0;
}

static int tty_clone_read(void* impl, void* buf, size_t len) {
	tty_clone_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	if (!h->tty) {
		h->tty = tty_create();
		if (!h->tty) {
			return -1;
		}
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

	if (h->tty) {
		tty_unref(h->tty);
	}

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
