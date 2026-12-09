/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <string.h>

#include "tty_internal.h"

static tty_t* tty_thread_boot_arg;

static void tty_ring_push(tty_t* tty, const keypacket_t* pkt) {
	if (tty->rcount == TTY_RING) {
		return;
	}

	tty->ring[tty->rtail] = *pkt;
	tty->rtail = (tty->rtail + 1) % TTY_RING;
	tty->rcount++;
}

static void tty_thread(void) {
	tty_t* tty = tty_thread_boot_arg;
	tty_thread_boot_arg = nullptr;

	for (;;) {
		uint32_t flags = irq_save_disable();
		if (tty->stop) {
			irq_restore(flags);
			break;
		}

		handle_t h = tty->in_dvc;
		unsigned gen = tty->in_gen;
		tty_mode_t mode = tty->mode;

		if (!h.ops) {
			wait_entry_t entry;
			wait_entry_init(&entry, sched_current());
			wait_queue_add(&tty->wake, &entry);
			task_block(sched_current());
			wait_queue_remove(&tty->wake, &entry);
			irq_restore(flags);
			continue;
		}

		if (h.inode) {
			inode_ref(h.inode);
		}

		irq_restore(flags);

		keypacket_t pkt;
		int n = h.ops->read(h.impl, &pkt, sizeof(pkt));

		if (h.inode) {
			inode_unref(h.inode);
		}

		flags = irq_save_disable();
		bool stale = tty->stop || gen != tty->in_gen;
		if (!stale && n == (int)sizeof(pkt)) {
			if (mode == TTYM_RAW) {
				tty_ring_push(tty, &pkt);
			}
		}
		
		bool pushed = (!stale && n == (int)sizeof(pkt) && mode == TTYM_RAW);
		irq_restore(flags);

		if (!stale && n == (int)sizeof(pkt) && mode == TTYM_COOKED) {
			tty_cooked_input(tty, &pkt);
		}

		if (pushed) {
			uint32_t wf = irq_save_disable();
			wait_queue_wake_all(&tty->rd_wait);
			irq_restore(wf);
		}

		if (n <= 0) {
			sched_schedule();
		}
	}

	tty->thread_done = true;
	task_do_exit(0);
}

int tty_start_thread(tty_t* tty) {
	tty_thread_boot_arg = tty;
	tty->thread_done = false;
	tty->thread = task_create(tty_thread);
	if (!tty->thread) {
		tty_thread_boot_arg = nullptr;
		tty->thread_done = true;
		return -1;
	}

	char name[TASK_NAME_MAX] = "tty";
	size_t n = tty_number_text(tty->tty_no, name + 3, sizeof(name) - 4);
	name[3 + n] = '\0';
	task_set_name(tty->thread, name);

	return 0;
}
