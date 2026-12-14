/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_TTY_H
#define _KERNEL_TTY_H

#include <kernel/handle/handle.h>
#include <stdint.h>
#include <kernel/handle/registry.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <stddef.h>
#include <panuti/kbd.h>

#define TTY_RING 64
#define TTY_COOKED_LINE_MAX 256
#define TTY_COOKED_READY_MAX 1024
#define TTY_COOKED_READY_LINES 64

typedef enum tty_mode {
	TTYM_COOKED,
	TTYM_RAW,
	TTYM_ASCII
} tty_mode_t;

typedef enum tty_inmode {
	TTY_INMODE_KEYPACKETS,
	TTY_INMODE_ASCII
} tty_inmode_t;

typedef struct tty_cooked {
	char line[TTY_COOKED_LINE_MAX];
	size_t len;
	char ready[TTY_COOKED_READY_MAX];
	size_t head;
	size_t count;
	size_t ready_lens[TTY_COOKED_READY_LINES];
	size_t ready_lens_head;
	size_t ready_lens_count;
	bool eof;
} tty_cooked_t;

typedef struct tty {
	int tty_no;
	int refcount;
	bool to_destroy;

	char in_path[REG_MAX_NAME_LEN];
	char out_path[REG_MAX_NAME_LEN];

	handle_t in_dvc;
	handle_t out_dvc;
	uint32_t in_gen;

	keypacket_t ring[TTY_RING];
	size_t rhead;
	size_t rtail;
	size_t rcount;

	uint8_t ascii_ring[TTY_RING * 8];
	size_t ascii_head;
	size_t ascii_tail;
	size_t ascii_count;

	wait_queue_t rd_wait;
	wait_queue_t wake;

	task_t* thread;
	bool stop;
	volatile bool thread_done;
	
	tty_mode_t mode;
	tty_inmode_t in_mode;
	bool echo;
	
	tty_cooked_t cooked;

	uint8_t esc_buf[16];
	uint8_t esc_len;
	bool esc_pending;

	uint32_t rows;
	uint32_t cols;
} tty_t;

void tty_init();
tty_t* tty_create();
void tty_unref(tty_t* tty);
bool tty_ref(tty_t* tty);

#endif