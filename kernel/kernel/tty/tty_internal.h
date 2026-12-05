/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_TTY_INTERNAL_H
#define _KERNEL_TTY_INTERNAL_H

#include <stddef.h>

void tty_clone_init(void);
size_t tty_number_text(int no, char* buf, size_t cap);

#endif
