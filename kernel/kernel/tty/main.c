/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/handle/registry.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include "tty_internal.h"
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/wait.h>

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

static void tty_node_path(int no, const char* node, char* buf, size_t cap) {
	tty_path(no, buf, cap);

	size_t len = strlen(buf);

	if (len + 1 < cap) {
		buf[len++] = '/';
	}

	while (*node && len + 1 < cap) {
		buf[len++] = *node++;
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

	uint32_t flags = irq_save_disable();
	tty->stop = true;
	wait_queue_wake_all(&tty->wake);
	wait_queue_wake_all(&tty->rd_wait);
	irq_restore(flags);

	while (!tty->thread_done) {
		sched_schedule();
	}

	tty_dvc_reset(tty);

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

bool tty_ref(tty_t* tty) {
	if (!tty || tty->refcount <= 0 || tty->to_destroy) {
		return false;
	}

	if (tty->refcount < INT_MAX) {
		tty->refcount++;
		return true;
	}

	return false;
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
		tty_list[i].thread_done = true;
		tty_list[i].mode = TTYM_COOKED;
		tty_list[i].in_mode = TTY_INMODE_KEYPACKETS;
		tty_list[i].echo = true;
		tty_list[i].rows = 25;
		tty_list[i].cols = 80;
		tty_cooked_init(&tty_list[i].cooked);
		wait_queue_init(&tty_list[i].rd_wait);
		wait_queue_init(&tty_list[i].wake);

		char node[48];

		tty_node_path((int)i, "tty", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_node_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "in", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_in_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "out", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_out_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "mode", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_mode_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "inmode", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_inmode_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "echo", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_echo_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "rows", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_rows_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		tty_node_path((int)i, "cols", node, sizeof(node));
		if (registry_add(node, INODE_DVC, &tty_list[i], &tty_cols_ops) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		if (tty_start_thread(&tty_list[i]) != 0) {
			tty_destroy(&tty_list[i]);
			return nullptr;
		}

		return &tty_list[i];
	}

	return nullptr;
}

void tty_init() {
	registry_mkdir("/tty");
	tty_clone_init();
}
