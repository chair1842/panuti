/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_TTY_INTERNAL_H
#define _KERNEL_TTY_INTERNAL_H

#include <kernel/handle/handle.h>
#include <kernel/tty.h>
#include <stddef.h>

void tty_clone_init(void);
void tty_dvc_reset(tty_t* tty);
size_t tty_number_text(int no, char* buf, size_t cap);
int tty_start_thread(tty_t* tty);

extern const handle_ops_t tty_node_ops;
extern const handle_ops_t tty_in_ops;
extern const handle_ops_t tty_out_ops;
extern const handle_ops_t tty_mode_ops;
extern const handle_ops_t tty_echo_ops;

#endif
