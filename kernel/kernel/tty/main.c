/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/handle/registry.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include "tty_internal.h"

// dynamic alloc would be nice...
static tty_t tty_list[64];

size_t tty_number_text(int no, char* buf, size_t cap) {
	char digits[16];
	size_t total = 0;
	size_t n;
	unsigned int value;

	if (no < 0) {
		return 0;
	}

	value = (unsigned int)no;

	do {
		digits[total++] = (char)('0' + (value % 10));
		value /= 10;
	} while (value != 0 && total < sizeof(digits));

	n = total < cap ? total : cap;

	for (size_t i = 0; i < n; i++) {
		buf[i] = digits[total - 1 - i];
	}

	return n;
}

static void tty_path(int no, char* buf, size_t cap) {
	char number[16];
	size_t n;
	size_t len = 0;

	if (cap == 0) {
		return;
	}

	n = tty_number_text(no, number, sizeof(number));

	for (size_t i = 0; i < sizeof("/tty/") - 1 && len + 1 < cap; i++) {
		buf[len++] = "/tty/"[i];
	}

	for (size_t i = 0; i < n && len + 1 < cap; i++) {
		buf[len++] = number[i];
	}

	buf[len] = '\0';
}

static void tty_remove_children(inode_t* dir) {
	dirent_t* d = dir->children;

	while (d) {
		dirent_t* next = d->next;
		bool self = (d->name_len == 1 && d->name[0] == '.');
		bool parent = (d->name_len == 2 && d->name[0] == '.' && d->name[1] == '.');

		if (!self && !parent) {
			if (d->inode && d->inode->type == INODE_DIR) {
				tty_remove_children(d->inode);
			}

			registry_unlink(dir, d->name, d->name_len);
		}

		d = next;
	}
}

static void tty_destroy(tty_t* tty) {
	tty->to_destroy = true;

	char path[32];
	tty_path(tty->tty_no, path, sizeof(path));
	inode_t* dir = registry_find(path);
	if (dir) {
		tty_remove_children(dir);

		inode_t* parent;
		const char* name;
		size_t namelen;

		if (registry_splitpath(registry_root(), path, &parent, &name, &namelen) == 0) {
			registry_unlink(parent, name, namelen);
		}
	}

	tty->refcount = 0;
	tty->to_destroy = false;
}

void tty_ref(tty_t* tty) {
	if (!tty) {
		return;
	}

	if (tty->refcount < INT_MAX) {
		tty->refcount++;
	}
}

void tty_unref(tty_t* tty) {
	if (!tty) {
		return;
	}
	
	if (--tty->refcount != 0) {
		return;
	}
	
	tty_destroy(tty);
}

tty_t* tty_create() {
	for (size_t i = 0; i < sizeof(tty_list) / sizeof(tty_list[0]); i++) {
		if (tty_list[i].refcount != 0) {
			continue;
		}

		char path[32];
		tty_path((int)i, path, sizeof(path));

		if (registry_mkdir(path) != 0 && !registry_find(path)) {
			return nullptr;
		}

		memset(&tty_list[i], 0, sizeof(tty_t));
		tty_list[i].tty_no = (int)i;
		tty_list[i].refcount = 1;
		tty_list[i].to_destroy = false;

		return &tty_list[i];
	}

	return nullptr;
}

void tty_init() {
	registry_mkdir("/tty");
	tty_clone_init();
}
