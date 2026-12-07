/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/wait.h>
#include <panuti/kbd.h>
#include <stddef.h>
#include <string.h>
#include "tty_internal.h"

static void tty_echo_buf(tty_t* tty, const char* buf, size_t len) {
	if (!tty->echo || !buf || len == 0) {
		return;
	}

	if (!tty->out_dvc.ops || !tty->out_dvc.ops->write) {
		return;
	}

	tty->out_dvc.ops->write(tty->out_dvc.impl, buf, len);
}

static bool tty_ready_push_locked(tty_cooked_t* c, const char* buf, size_t len) {
	if (len == 0) {
		return false;
	}

	if (c->ready_lens_count >= TTY_COOKED_READY_LINES) {
		return false;
	}

	if (c->count + len > TTY_COOKED_READY_MAX) {
		return false;
	}

	size_t slot = (c->ready_lens_head + c->ready_lens_count) % TTY_COOKED_READY_LINES;
	c->ready_lens[slot] = len;
	c->ready_lens_count++;

	for (size_t i = 0; i < len; i++) {
		size_t idx = (c->head + c->count) % TTY_COOKED_READY_MAX;
		c->ready[idx] = buf[i];
		c->count++;
	}

	return true;
}

void tty_cooked_init(tty_cooked_t* c) {
	memset(c, 0, sizeof(*c));
}

void tty_cooked_flush(tty_t* tty) {
	uint32_t flags = irq_save_disable();
	memset(&tty->cooked, 0, sizeof(tty->cooked));
	irq_restore(flags);
	wait_queue_wake_all(&tty->rd_wait);
}

bool tty_cooked_ready(tty_t* tty) {
	uint32_t flags = irq_save_disable();
	bool ready = tty->cooked.count > 0 || tty->cooked.eof;
	irq_restore(flags);
	return ready;
}

void tty_cooked_input(tty_t* tty, const keypacket_t* pkt) {
	if (!pkt->pressed) {
		return;
	}

	char c = 0;

	switch (pkt->keycode) {
		case KEYCODE_ENTER:
			c = '\n';
			break;
		case KEYCODE_BACKSPACE:
			c = '\b';
			break;
		case KEYCODE_TAB:
			c = '\t';
			break;
		default:
			c = keypacket_to_ascii(*pkt);
			break;
	}

	if (c == 0) {
		return;
	}

	if (pkt->ctrl && c >= 'a' && c <= 'z') {
		c = (char)(c - 'a' + 1);
	} else if (pkt->ctrl && c >= 'A' && c <= 'Z') {
		c = (char)(c - 'A' + 1);
	}

	char echo[16];
	size_t echo_len = 0;
	bool wake = false;

	uint32_t flags = irq_save_disable();
	tty_cooked_t* cd = &tty->cooked;

	switch ((unsigned char)c) {
		case '\n':
		case '\r': {
			char out[TTY_COOKED_LINE_MAX];
			size_t n = cd->len;
			if (n > sizeof(out) - 1) {
				n = sizeof(out) - 1;
			}
			
			memcpy(out, cd->line, n);
			if (n < sizeof(out)) {
				out[n++] = '\n';
			}
			
			if (tty_ready_push_locked(cd, out, n)) {
				cd->len = 0;
				echo[0] = '\n';
				echo_len = 1;
				wake = true;
			} else {
				cd->len = 0;
			}
			
			break;
		}
		case 0x04:
			if (cd->len == 0) {
				cd->eof = true;
				wake = true;
			} else {
				char out[TTY_COOKED_LINE_MAX];
				size_t n = cd->len;
				if (n > sizeof(out)) {
					n = sizeof(out);
				}
				memcpy(out, cd->line, n);
				if (tty_ready_push_locked(cd, out, n)) {
					cd->len = 0;
					wake = true;
				} else {
					cd->len = 0;
				}
			}
			
			break;
		case 0x08:
		case 0x7f:
			if (cd->len > 0) {
				char erased = cd->line[cd->len - 1];
				cd->len--;
				if (erased == '\t') {
					memcpy(echo, "\b \b\b \b\b \b\b \b", 12);
					echo_len = 12;
				} else {
					memcpy(echo, "\b \b", 3);
					echo_len = 3;
				}
			}
			
			break;
		case 0x15:
			while (cd->len > 0) {
				char erased = cd->line[cd->len - 1];
				cd->len--;
				if (erased == '\t') {
					if (echo_len + 12 <= sizeof(echo)) {
						memcpy(echo + echo_len, "\b \b\b \b\b \b\b \b", 12);
						echo_len += 12;
					}
				} else {
					if (echo_len + 3 <= sizeof(echo)) {
						memcpy(echo + echo_len, "\b \b", 3);
						echo_len += 3;
					}
				}
				
				if (echo_len + 12 > sizeof(echo)) {
					irq_restore(flags);
					tty_echo_buf(tty, echo, echo_len);
					echo_len = 0;
					flags = irq_save_disable();
					cd = &tty->cooked;
				}
			}
			
			break;
		case 0x03:
			break;
		default:
			if (c == '\t' || ((unsigned char)c >= 0x20 && c != 0x7f)) {
				if (cd->len < TTY_COOKED_LINE_MAX - 1) {
					cd->line[cd->len++] = c;
					echo[0] = c;
					echo_len = 1;
				}
			}
			
			break;
	}

	irq_restore(flags);

	if (echo_len > 0) {
		tty_echo_buf(tty, echo, echo_len);
	}

	if (wake) {
		wait_queue_wake_all(&tty->rd_wait);
	}
}

int tty_cooked_read(tty_t* tty, void* buf, size_t len) {
	tty_cooked_t* c = &tty->cooked;

	if (len == 0) {
		return 0;
	}

	for (;;) {
		uint32_t flags = irq_save_disable();

		if (c->count > 0 || c->eof || tty->stop) {
			if (c->count == 0) {
				if (c->eof) {
					c->eof = false;
				}
				irq_restore(flags);
				return 0;
			}

			size_t line_len = c->ready_lens[c->ready_lens_head];
			size_t n = line_len < len ? line_len : len;

			for (size_t i = 0; i < n; i++) {
				((char*)buf)[i] = c->ready[(c->head + i) % TTY_COOKED_READY_MAX];
			}

			c->head = (c->head + n) % TTY_COOKED_READY_MAX;
			c->count -= n;
			c->ready_lens[c->ready_lens_head] -= n;

			if (c->ready_lens[c->ready_lens_head] == 0) {
				c->ready_lens_head = (c->ready_lens_head + 1) % TTY_COOKED_READY_LINES;
				c->ready_lens_count--;
			}

			irq_restore(flags);
			return (int)n;
		}

		wait_entry_t entry;
		wait_entry_init(&entry, sched_current());
		wait_queue_add(&tty->rd_wait, &entry);
		task_block(sched_current());
		wait_queue_remove(&tty->rd_wait, &entry);
		irq_restore(flags);
	}
}
