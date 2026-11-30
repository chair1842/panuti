/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_MOUSE_CORE_H
#define _KERNEL_MOUSE_CORE_H

#include <kernel/sched/wait.h>
#include <panuti/mouse.h>

void mouse_core_init(void);
void mouse_core_push(mousepacket_t packet);
int mouse_core_read(mousepacket_t* out);
int mouse_core_try_read(mousepacket_t* out);
int mouse_core_ready(void);
wait_queue_t* mouse_core_waitq(void);

#endif
