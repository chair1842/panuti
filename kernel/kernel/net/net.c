/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/irq.h>
#include <kernel/klog.h>
#include <kernel/net.h>
#include <kernel/nic.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <kernel/timer.h>
#include <lwip/etharp.h>
#include <lwip/init.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/timeouts.h>
#include <netif/ethernet.h>
#include <string.h>
#include <lwip/dhcp.h>
#include "probe.h"

#define NET_RX_BUDGET 32

static struct netif netifs[NIC_MAX];

static err_t net_linkoutput(struct netif* netif, struct pbuf* p) {
	static uint8_t frame[NIC_MAX_FRAME];
	nic_t* nic = netif->state;

	if (p->tot_len > sizeof(frame)) {
		return ERR_BUF;
	}

	pbuf_copy_partial(p, frame, p->tot_len, 0);

	return nic->send(nic, frame, p->tot_len) == 0 ? ERR_OK : ERR_IF;
}

static err_t net_netif_init(struct netif* netif) {
	nic_t* nic = netif->state;

	netif->name[0] = 'e';
	netif->name[1] = 'n';
	netif->mtu = 1500;
	netif->hwaddr_len = ETH_HWADDR_LEN;
	memcpy(netif->hwaddr, nic->mac, ETH_HWADDR_LEN);
	netif->output = etharp_output;
	netif->linkoutput = net_linkoutput;
	netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;

	return ERR_OK;
}

static void net_status(struct netif* netif) {
	if (ip4_addr_isany_val(*netif_ip4_addr(netif))) {
		return;
	}

	klog(KLOG_INFO, "net: en%u got %s\n", netif->num, ip4addr_ntoa(netif_ip4_addr(netif)));
	net_probe(netif);
}

static void net_add_interfaces(void) {
	for (uint32_t i = 0; nic_get(i); i++) {
		struct netif* netif = &netifs[i];

		if (!netif_add(netif, nullptr, nullptr, nullptr, nic_get(i), net_netif_init, netif_input)) {
			klog(KLOG_WARN, "net: failed to add interface %u\n", i);
			continue;
		}

		netif_set_link_up(netif);
		netif_set_up(netif);
		netif_set_status_callback(netif, net_status);

		if (!netif_default) {
			netif_set_default(netif);
		}

		klog(KLOG_INFO, "net: en%u is up\n", netif->num);

		if (dhcp_start(netif) != ERR_OK) {
			klog(KLOG_WARN, "net: DHCP failed to start on en%u\n", netif->num);
		}
	}
}

static void net_poll_nic(struct netif* netif) {
	static uint8_t frame[NIC_MAX_FRAME];
	nic_t* nic = netif->state;

	for (int i = 0; i < NET_RX_BUDGET; i++) {
		int length = nic->recv(nic, frame, sizeof(frame));
		if (length <= 0) {
			break;
		}

		struct pbuf* p = pbuf_alloc(PBUF_RAW, (u16_t)length, PBUF_POOL);
		if (!p) {
			continue;
		}

		pbuf_take(p, frame, (u16_t)length);

		if (netif->input(p, netif) != ERR_OK) {
			pbuf_free(p);
		}
	}
}

static void net_sleep(void) {
	wait_entry_t entries[NIC_MAX];
	task_t* self = sched_current();
	uint32_t flags = irq_save_disable();

	for (uint32_t i = 0; nic_get(i); i++) {
		if (nic_get(i)->pending(nic_get(i))) {
			irq_restore(flags);
			return;
		}
	}

	for (uint32_t i = 0; nic_get(i); i++) {
		wait_entry_init(&entries[i], self);
		wait_queue_add(nic_get(i)->rx_waitq, &entries[i]);
	}

	self->wake_at = timer_get_ticks() + 1;
	task_block(self);
	self->wake_at = 0;

	for (uint32_t i = 0; nic_get(i); i++) {
		wait_queue_remove(nic_get(i)->rx_waitq, &entries[i]);
	}

	irq_restore(flags);
}

static void net_thread(void) {
	lwip_init();
	net_add_interfaces();

	for (;;) {
		for (uint32_t i = 0; nic_get(i); i++) {
			if (netifs[i].state) {
				net_poll_nic(&netifs[i]);
			}
		}

		sys_check_timeouts();
		net_sleep();
	}
}

int net_init(void) {
	if (!nic_get(0)) {
		return 0;
	}

	task_t* task = task_create(net_thread);

	if (!task) {
		return -1;
	}

	task_set_name(task, "net");
	task->killable = false;

	return 0;
}
