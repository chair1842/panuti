/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/nic.h>

static nic_t* nics[NIC_MAX];
static uint32_t nic_count;

int nic_register(nic_t* nic) {
	if (!nic || !nic->send || !nic->recv || !nic->pending || !nic->rx_waitq || nic_count >= NIC_MAX) {
		return -1;
	}

	nics[nic_count++] = nic;
	return 0;
}

nic_t* nic_get(uint32_t index) {
	return index < nic_count ? nics[index] : nullptr;
}
