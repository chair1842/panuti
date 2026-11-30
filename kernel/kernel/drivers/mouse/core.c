/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/mouse/core.h>
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>

#define MOUSE_QUEUE_SIZE 64

typedef struct {
	mousepacket_t buffer[MOUSE_QUEUE_SIZE];
	size_t head;
	size_t tail;
	size_t count;
	wait_queue_t waiters;
} mouse_queue_t;

static mouse_queue_t queue;

static int queue_try_read(mousepacket_t* out) {
	if (queue.count == 0) {
		return -1;
	}

	*out = queue.buffer[queue.head];
	queue.head = (queue.head + 1) % MOUSE_QUEUE_SIZE;
	queue.count--;
	return 0;
}

void mouse_core_init(void) {
	queue = (mouse_queue_t){0};
	wait_queue_init(&queue.waiters);
}

void mouse_core_push(mousepacket_t packet) {
	uint32_t flags = irq_save_disable();

	if (queue.count == MOUSE_QUEUE_SIZE) {
		queue.head = (queue.head + 1) % MOUSE_QUEUE_SIZE;
		queue.count--;
	}

	queue.buffer[queue.tail] = packet;
	queue.tail = (queue.tail + 1) % MOUSE_QUEUE_SIZE;
	queue.count++;
	wait_queue_wake_all(&queue.waiters);

	irq_restore(flags);
}

int mouse_core_read(mousepacket_t* out) {
	wait_entry_t entry;

	while (1) {
		uint32_t flags = irq_save_disable();

		if (queue_try_read(out) == 0) {
			irq_restore(flags);
			return 0;
		}

		task_t* self = sched_current();
		if (!self || self->kill_pending) {
			irq_restore(flags);
			return -1;
		}

		wait_entry_init(&entry, self);
		wait_queue_add(&queue.waiters, &entry);
		task_block(self);
		wait_queue_remove(&queue.waiters, &entry);

		if (self->kill_pending) {
			irq_restore(flags);
			return -1;
		}

		irq_restore(flags);
	}
}

int mouse_core_try_read(mousepacket_t* out) {
	uint32_t flags = irq_save_disable();
	int rc = queue_try_read(out);
	irq_restore(flags);
	return rc;
}

int mouse_core_ready(void) {
	return queue.count > 0;
}

wait_queue_t* mouse_core_waitq(void) {
	return &queue.waiters;
}
