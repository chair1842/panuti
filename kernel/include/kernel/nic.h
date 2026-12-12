/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_NIC_H
#define _KERNEL_NIC_H

#include <stddef.h>
#include <stdint.h>
#include <kernel/sched/wait.h>

#define NIC_MAX 4u
#define NIC_MAX_FRAME 1792u

typedef struct nic {
	uint8_t mac[6];
	void* priv;
	wait_queue_t* rx_waitq;

	int (*send)(struct nic* nic, const void* frame, size_t length);
	int (*recv)(struct nic* nic, void* frame, size_t capacity);
	int (*pending)(struct nic* nic);
} nic_t;

int nic_register(nic_t* nic);
nic_t* nic_get(uint32_t index);

#endif
