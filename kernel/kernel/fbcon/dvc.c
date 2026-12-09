/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/fbcon/fbcon.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// cnosole section

static int fbcon_console_write(void* impl, const void* buf, size_t len) {
	(void)impl;
	fbcon_write((const char*)buf, len);

	return (int)len;
}

static const handle_ops_t fbcon_console_ops = {
	.read = op_not_supported_rw,
	.write = fbcon_console_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.close = op_not_supported_close,
};

// stuff

typedef struct fbcon_uint_handle {
	char text[16];
	size_t len;
	size_t pos;
} fbcon_uint_handle_t;

static void fbcon_uint_format(fbcon_uint_handle_t* h, unsigned int value) {
	char digits[16];
	size_t total = 0;

	do {
		digits[total++] = (char)('0' + (value % 10));
		value /= 10;
	} while (value != 0 && total < sizeof(digits));

	h->len = total < sizeof(h->text) ? total : sizeof(h->text) - 1;
	for (size_t i = 0; i < h->len; i++) {
		h->text[i] = digits[total - 1 - i];
	}

	h->text[h->len] = '\0';
	h->pos = 0;
}

static int fbcon_uint_open(void* impl, void** out_impl) {
	uintptr_t kind = (uintptr_t)impl;
	fbcon_uint_handle_t* h = kmalloc(sizeof(*h), alignof(fbcon_uint_handle_t));
	if (!h) {
		return -1;
	}

	int value = kind ? fbcon_get_rows() : fbcon_get_cols();
	if (value < 0) {
		value = 0;
	}

	fbcon_uint_format(h, (unsigned int)value);

	*out_impl = h;
	return 0;
}

static int fbcon_uint_read(void* impl, void* buf, size_t len) {
	fbcon_uint_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, h->text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int fbcon_uint_close(void* impl, struct task* self) {
	(void)self;
	kfree(impl);
	return 0;
}

static const handle_ops_t fbcon_uint_ops = {
	.open = fbcon_uint_open,
	.read = fbcon_uint_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = fbcon_uint_close,
};

void fbcon_dvc_init(void) {
	registry_mkdir("/dvc/fbcon");
	registry_add("/dvc/fbcon/console", INODE_DVC, nullptr, &fbcon_console_ops);
	registry_add("/dvc/fbcon/rows", INODE_DVC, (void*)(uintptr_t)1, &fbcon_uint_ops);
	registry_add("/dvc/fbcon/cols", INODE_DVC, (void*)(uintptr_t)0, &fbcon_uint_ops);
}
