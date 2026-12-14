/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <stddef.h>
#include <string.h>
#include "tty_internal.h"
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/wait.h>
#include <panuti/kbd.h>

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

static int tty_node_write(void* impl, const void* buf, size_t len) {
	tty_t* tty = impl;

	if (!tty->out_dvc.ops || !tty->out_dvc.ops->write) {
		return -1;
	}

	return tty->out_dvc.ops->write(tty->out_dvc.impl, buf, len);
}

static keypacket_t tty_ring_pop(tty_t* tty) {
	keypacket_t pkt = tty->ring[tty->rhead];
	tty->rhead = (tty->rhead + 1) % TTY_RING;
	tty->rcount--;
	return pkt;
}

static int tty_node_read(void* impl, void* buf, size_t len) {
	tty_t* tty = impl;

	if (tty->mode == TTYM_COOKED) {
		return tty_cooked_read(tty, buf, len);
	}

	if (tty->mode == TTYM_ASCII) {
		uint8_t* out = buf;
		uint32_t flags = irq_save_disable();

		while (tty->ascii_count == 0 && !tty->stop) {
			wait_entry_t entry;
			wait_entry_init(&entry, sched_current());
			wait_queue_add(&tty->rd_wait, &entry);
			task_block(sched_current());
			wait_queue_remove(&tty->rd_wait, &entry);
		}

		if (tty->ascii_count == 0) {
			irq_restore(flags);
			return 0;
		}

		size_t n = 0;
		while (n < len && tty->ascii_count > 0) {
			out[n++] = tty->ascii_ring[tty->ascii_head];
			tty->ascii_head = (tty->ascii_head + 1) % sizeof(tty->ascii_ring);
			tty->ascii_count--;
		}

		irq_restore(flags);
		return (int)n;
	}

	if (len < sizeof(keypacket_t)) {
		return -1;
	}

	uint32_t flags = irq_save_disable();

	while (tty->rcount == 0 && !tty->stop) {
		wait_entry_t entry;
		wait_entry_init(&entry, sched_current());
		wait_queue_add(&tty->rd_wait, &entry);
		task_block(sched_current());
		wait_queue_remove(&tty->rd_wait, &entry);
	}

	if (tty->rcount == 0) {
		irq_restore(flags);
		return 0;
	}

	size_t max = len / sizeof(keypacket_t);
	size_t n = 0;
	keypacket_t* out = buf;

	while (n < max && tty->rcount > 0) {
		out[n++] = tty_ring_pop(tty);
	}

	irq_restore(flags);

	return (int)(n * sizeof(keypacket_t));
}

static int tty_node_ready(void* impl) {
	tty_t* tty = impl;

	if (tty->mode == TTYM_COOKED) {
		return tty_cooked_ready(tty) ? 1 : 0;
	}

	uint32_t flags = irq_save_disable();
	int ready = (tty->mode == TTYM_ASCII) ? (tty->ascii_count > 0) : (tty->rcount > 0);
	irq_restore(flags);

	return ready ? 1 : 0;
}

static struct wait_queue* tty_node_waitq(void* impl) {
	tty_t* tty = impl;
	return &tty->rd_wait;
}

const handle_ops_t tty_node_ops = {
	.open = tty_node_open,
	.read = tty_node_read,
	.write = tty_node_write,
	.activate = op_not_supported_act,
	.ready = tty_node_ready,
	.waitq = tty_node_waitq,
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

static void tty_handle_clear(handle_t* h) {
	if (h->inode) {
		inode_unref(h->inode);
	}

	h->type = INODE_NONE;
	h->impl = nullptr;
	h->ops = nullptr;
	h->inode = nullptr;
}

void tty_dvc_reset(tty_t* tty) {
	if (!tty) {
		return;
	}

	tty_handle_clear(&tty->in_dvc);
	tty_handle_clear(&tty->out_dvc);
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

	char path[REG_MAX_NAME_LEN];
	memcpy(path, buf, len);

	while (len > 0) {
		char c = path[len - 1];

		if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
			break;
		}

		len--;
	}

	path[len] = '\0';

	char* field = tty_path_field(h->tty, out);
	handle_t* dvc = out ? &h->tty->out_dvc : &h->tty->in_dvc;

	if (len == 0) {
		uint32_t flags = irq_save_disable();
		tty_handle_clear(dvc);
		field[0] = '\0';
		if (!out) {
			h->tty->in_gen++;
			h->tty->rcount = 0;
			h->tty->rhead = 0;
			h->tty->rtail = 0;
			memset(&h->tty->cooked, 0, sizeof(h->tty->cooked));
		}
		
		irq_restore(flags);

		if (!out) {
			wait_queue_wake_all(&h->tty->wake);
			wait_queue_wake_all(&h->tty->rd_wait);
		}

		h->pos = 0;
		return 0;
	}

	handle_t built = {0};

	if (!handle_build(path, &built) || !built.ops) {
		if (built.inode) {
			inode_unref(built.inode);
		}

		return -1;
	}

	uint32_t flags = irq_save_disable();
	tty_handle_clear(dvc);
	*dvc = built;
	memcpy(field, path, len);
	field[len] = '\0';
	if (!out) {
		h->tty->in_gen++;
		h->tty->rcount = 0;
		h->tty->rhead = 0;
		h->tty->rtail = 0;
		h->tty->ascii_count = 0;
		h->tty->ascii_head = 0;
		h->tty->ascii_tail = 0;
		h->tty->esc_pending = false;
		h->tty->esc_len = 0;
		memset(&h->tty->cooked, 0, sizeof(h->tty->cooked));
	}
	
	irq_restore(flags);

	if (!out) {
		wait_queue_wake_all(&h->tty->wake);
		wait_queue_wake_all(&h->tty->rd_wait);
	}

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

// mode node section

typedef struct tty_mode_handle {
	tty_t* tty;
	size_t pos;
} tty_mode_handle_t;

static const char* tty_mode_name(tty_mode_t mode) {
	switch (mode) {
		case TTYM_RAW:
			return "raw";
		case TTYM_ASCII:
			return "ascii";
		case TTYM_COOKED:
		default:
			return "cooked";
	}
}

static int tty_mode_open(void* impl, void** out_impl) {
	tty_t* tty = impl;

	if (!tty_ref(tty)) {
		return -1;
	}

	tty_mode_handle_t* h = kmalloc(sizeof(*h), alignof(tty_mode_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->pos = 0;
	*out_impl = h;

	return 0;
}

static int tty_mode_read(void* impl, void* buf, size_t len) {
	tty_mode_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	const char* text = tty_mode_name(h->tty->mode);
	size_t total = strlen(text);

	if (h->pos >= total) {
		return 0;
	}

	size_t avail = total - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int tty_mode_write(void* impl, const void* buf, size_t len) {
	tty_mode_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	char text[16];
	if (len >= sizeof(text)) {
		return -1;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	while (len > 0) {
		char c = text[len - 1];

		if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
			break;
		}

		text[--len] = '\0';
	}

	tty_mode_t mode;

	if (strcmp(text, "raw") == 0) {
		mode = TTYM_RAW;
	} else if (strcmp(text, "cooked") == 0) {
		mode = TTYM_COOKED;
	} else if (strcmp(text, "ascii") == 0) {
		mode = TTYM_ASCII;
	} else {
		return -1;
	}

	uint32_t flags = irq_save_disable();
	h->tty->mode = mode;
	h->tty->rcount = 0;
	h->tty->rhead = 0;
	h->tty->rtail = 0;
	h->tty->ascii_count = 0;
	h->tty->ascii_head = 0;
	h->tty->ascii_tail = 0;
	h->tty->esc_pending = false;
	h->tty->esc_len = 0;
	memset(&h->tty->cooked, 0, sizeof(h->tty->cooked));
	irq_restore(flags);
	wait_queue_wake_all(&h->tty->rd_wait);

	h->pos = 0;

	return (int)len;
}

static int tty_mode_close(void* impl, struct task* self) {
	(void)self;

	tty_mode_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);

	return 0;
}

const handle_ops_t tty_mode_ops = {
	.open = tty_mode_open,
	.read = tty_mode_read,
	.write = tty_mode_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_mode_close,
};

// inmode node section

typedef struct tty_inmode_handle {
	tty_t* tty;
	size_t pos;
} tty_inmode_handle_t;

static const char* tty_inmode_name(tty_inmode_t mode) {
	switch (mode) {
		case TTY_INMODE_ASCII:
			return "ascii";
		case TTY_INMODE_KEYPACKETS:
		default:
			return "keypackets";
	}
}

static int tty_inmode_open(void* impl, void** out_impl) {
	tty_t* tty = impl;

	if (!tty_ref(tty)) {
		return -1;
	}

	tty_inmode_handle_t* h = kmalloc(sizeof(*h), alignof(tty_inmode_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->pos = 0;
	*out_impl = h;

	return 0;
}

static int tty_inmode_read(void* impl, void* buf, size_t len) {
	tty_inmode_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	const char* text = tty_inmode_name(h->tty->in_mode);
	size_t total = strlen(text);

	if (h->pos >= total) {
		return 0;
	}

	size_t avail = total - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int tty_inmode_write(void* impl, const void* buf, size_t len) {
	tty_inmode_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	char text[16];
	if (len >= sizeof(text)) {
		return -1;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	while (len > 0) {
		char c = text[len - 1];
		if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
			break;
		}
		text[--len] = '\0';
	}

	tty_inmode_t mode;
	if (strcmp(text, "keypackets") == 0) {
		mode = TTY_INMODE_KEYPACKETS;
	} else if (strcmp(text, "ascii") == 0) {
		mode = TTY_INMODE_ASCII;
	} else {
		return -1;
	}

	uint32_t flags = irq_save_disable();
	h->tty->in_mode = mode;
	h->tty->rcount = 0;
	h->tty->rhead = 0;
	h->tty->rtail = 0;
	h->tty->ascii_count = 0;
	h->tty->ascii_head = 0;
	h->tty->ascii_tail = 0;
	h->tty->esc_pending = false;
	h->tty->esc_len = 0;
	memset(&h->tty->cooked, 0, sizeof(h->tty->cooked));
	irq_restore(flags);
	wait_queue_wake_all(&h->tty->rd_wait);
	wait_queue_wake_all(&h->tty->wake);

	h->pos = 0;
	return (int)len;
}

static int tty_inmode_close(void* impl, struct task* self) {
	(void)self;

	tty_inmode_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);
	return 0;
}

const handle_ops_t tty_inmode_ops = {
	.open = tty_inmode_open,
	.read = tty_inmode_read,
	.write = tty_inmode_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_inmode_close,
};

// echo node section

typedef struct tty_echo_handle {
	tty_t* tty;
	size_t pos;
} tty_echo_handle_t;

static const char* tty_echo_name(bool echo) {
	return echo ? "true" : "false";
}

static int tty_echo_open(void* impl, void** out_impl) {
	tty_t* tty = impl;

	if (!tty_ref(tty)) {
		return -1;
	}

	tty_echo_handle_t* h = kmalloc(sizeof(*h), alignof(tty_echo_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->pos = 0;
	*out_impl = h;

	return 0;
}

static int tty_echo_read(void* impl, void* buf, size_t len) {
	tty_echo_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	const char* text = tty_echo_name(h->tty->echo);
	size_t total = strlen(text);

	if (h->pos >= total) {
		return 0;
	}

	size_t avail = total - h->pos;
	size_t n = avail < len ? avail : len;

	memcpy(buf, text + h->pos, n);
	h->pos += n;

	return (int)n;
}

static int tty_echo_write(void* impl, const void* buf, size_t len) {
	tty_echo_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	char text[16];
	if (len >= sizeof(text)) {
		return -1;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	while (len > 0) {
		char c = text[len - 1];

		if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
			break;
		}

		text[--len] = '\0';
	}

	if (strcmp(text, "true") == 0) {
		h->tty->echo = true;
	} else if (strcmp(text, "false") == 0) {
		h->tty->echo = false;
	} else {
		return -1;
	}

	h->pos = 0;

	return (int)len;
}

static int tty_echo_close(void* impl, struct task* self) {
	(void)self;

	tty_echo_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);

	return 0;
}

const handle_ops_t tty_echo_ops = {
	.open = tty_echo_open,
	.read = tty_echo_read,
	.write = tty_echo_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_echo_close,
};

// rows and cols node section

typedef struct tty_uint_handle {
	tty_t* tty;
	size_t pos;
	bool rows;
} tty_uint_handle_t;

static uint32_t* tty_uint_field(tty_t* tty, bool rows) {
	return rows ? &tty->rows : &tty->cols;
}

static int tty_uint_open(tty_t* tty, void** out_impl, bool rows) {
	if (!tty_ref(tty)) {
		return -1;
	}

	tty_uint_handle_t* h = kmalloc(sizeof(*h), alignof(tty_uint_handle_t));
	if (!h) {
		tty_unref(tty);
		return -1;
	}

	h->tty = tty;
	h->pos = 0;
	h->rows = rows;
	*out_impl = h;

	return 0;
}

static int tty_uint_read(void* impl, void* buf, size_t len) {
	tty_uint_handle_t* h = impl;
	if (!h) {
		return -1;
	}

	char text[16];
	uint32_t value = *tty_uint_field(h->tty, h->rows);
	size_t total = 0;
	char digits[16];

	if (value == 0) {
		digits[total++] = '0';
	} else {
		while (value != 0 && total < sizeof(digits)) {
			digits[total++] = (char)('0' + (value % 10));
			value /= 10;
		}
	}

	for (size_t i = 0; i < total; i++) {
		text[i] = digits[total - 1 - i];
	}

	if (h->pos >= total) {
		return 0;
	}

	size_t avail = total - h->pos;
	size_t n = avail < len ? avail : len;
	memcpy(buf, text + h->pos, n);
	h->pos += n;
	return (int)n;
}

static int tty_uint_write(void* impl, const void* buf, size_t len) {
	tty_uint_handle_t* h = impl;
	if (!h || len == 0) {
		return -1;
	}

	char text[16];
	if (len >= sizeof(text)) {
		return -1;
	}

	memcpy(text, buf, len);
	text[len] = '\0';

	while (len > 0) {
		char c = text[len - 1];
		if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
			break;
		}
		
		text[--len] = '\0';
	}

	if (len == 0) {
		return -1;
	}

	uint32_t value = 0;
	for (size_t i = 0; i < len; i++) {
		if (text[i] < '0' || text[i] > '9') {
			return -1;
		}
		
		value = value * 10 + (uint32_t)(text[i] - '0');
		if (value == 0) {
			return -1;
		}
	}

	*tty_uint_field(h->tty, h->rows) = value;
	h->pos = 0;
	return (int)len;
}

static int tty_uint_close(void* impl, struct task* self) {
	(void)self;

	tty_uint_handle_t* h = impl;
	if (!h) {
		return 0;
	}

	tty_unref(h->tty);
	kfree(h);
	return 0;
}

static int tty_rows_open(void* impl, void** out_impl) {
	return tty_uint_open(impl, out_impl, true);
}

static int tty_cols_open(void* impl, void** out_impl) {
	return tty_uint_open(impl, out_impl, false);
}

const handle_ops_t tty_rows_ops = {
	.open = tty_rows_open,
	.read = tty_uint_read,
	.write = tty_uint_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_uint_close,
};

const handle_ops_t tty_cols_ops = {
	.open = tty_cols_open,
	.read = tty_uint_read,
	.write = tty_uint_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.seek = op_seek_ignore,
	.close = tty_uint_close,
};