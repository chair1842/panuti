/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_TTY_H
#define _KERNEL_TTY_H

#include <stdint.h>

typedef struct tty {
	int tty_no;
	int refcount;
	bool to_destroy;
} tty_t;

void tty_init();
tty_t* tty_create();
void tty_unref(tty_t* tty);
void tty_ref(tty_t* tty);

#endif