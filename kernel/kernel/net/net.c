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
#include <kernel/memman/slab.h>
#include "internal.h"

#define NET_RX_BUDGET 32

static struct netif netifs[NIC_MAX];

struct net_request {
	net_request_fn_t fn;
	struct net_request* next;
	wait_queue_t waiter;
	int result;
	bool done;
	uint8_t refs;
	uint8_t data[] __attribute__((aligned(8)));
};

static net_request_t* request_head;
static net_request_t* request_tail;
static wait_queue_t request_waitq;
static task_t* net_task;

static void net_request_unref(net_request_t* req) {
	uint32_t flags = irq_save_disable();

	if (--req->refs == 0) {
		kfree(req);
	}

	irq_restore(flags);
}

int net_call(net_request_fn_t fn, void* data, size_t size) {
	task_t* self = sched_current();
	if (!fn || !net_task || !self || self == net_task) {
		return -1;
	}

	uint32_t flags = irq_save_disable();

	net_request_t* req = kmalloc(sizeof(*req) + size, 8);
	if (!req) {
		irq_restore(flags);
		return -1;
	}

	req->fn = fn;
	req->next = nullptr;
	req->result = -1;
	req->done = false;
	req->refs = 2;
	wait_queue_init(&req->waiter);

	if (size) {
		memcpy(req->data, data, size);
	}

	if (request_tail) {
		request_tail->next = req;
	} else {
		request_head = req;
	}
	
	request_tail = req;

	wait_queue_wake_all(&request_waitq);

	while (!req->done && !self->kill_pending) {
		wait_entry_t entry;

		wait_entry_init(&entry, self);
		wait_queue_add(&req->waiter, &entry);
		task_block(self);
		wait_queue_remove(&req->waiter, &entry);
	}

	int result = req->done ? req->result : -1;

	if (req->done && size) {
		memcpy(data, req->data, size);
	}

	irq_restore(flags);
	net_request_unref(req);

	return result;
}

int net_post(net_request_fn_t fn, const void* data, size_t size) {
	if (!fn || !net_task) {
		return -1;
	}

	uint32_t flags = irq_save_disable();

	net_request_t* req = kmalloc(sizeof(*req) + size, 8);

	if (!req) {
		irq_restore(flags);
		return -1;
	}

	req->fn = fn;
	req->next = nullptr;
	req->result = -1;
	req->done = false;
	req->refs = 1;
	wait_queue_init(&req->waiter);

	if (size) {
		memcpy(req->data, data, size);
	}

	if (request_tail) {
		request_tail->next = req;
	} else {
		request_head = req;
	}
	
	request_tail = req;

	wait_queue_wake_all(&request_waitq);
	irq_restore(flags);

	return 0;
}

void net_request_complete(net_request_t* req, int result) {
	uint32_t flags = irq_save_disable();

	req->result = result;
	req->done = true;
	wait_queue_wake_all(&req->waiter);

	irq_restore(flags);
	net_request_unref(req);
}

static void net_run_requests(void) {
	uint32_t flags = irq_save_disable();

	net_request_t* req = request_head;
	request_head = nullptr;
	request_tail = nullptr;

	irq_restore(flags);

	while (req) {
		net_request_t* next = req->next;

		req->fn(req, req->data);
		req = next;
	}
}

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

struct netif* net_get_netif(uint32_t index) {
	return index < NIC_MAX && netifs[index].state ? &netifs[index] : nullptr;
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
	wait_entry_t request_entry;

	if (request_head) {
		irq_restore(flags);
		return;
	}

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

	wait_entry_init(&request_entry, self);
	wait_queue_add(&request_waitq, &request_entry);

	self->wake_at = timer_get_ticks() + 1;
	task_block(self);
	self->wake_at = 0;

	wait_queue_remove(&request_waitq, &request_entry);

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

		net_run_requests();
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
	net_task = task;

	netfs_init();
	net_tcp_init();
	net_udp_init();
	net_ip_init();

	return 0;
}
