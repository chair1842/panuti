/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/mouse/core.h>
#include <kernel/mouse/dvc.h>
#include <panuti/inode_type.h>
#include <panuti/mouse.h>
#include <string.h>

static int mouse_dvc_read(void* impl, void* buf, size_t len) {
	(void)impl;

	if (len < sizeof(mousepacket_t)) {
		return 0;
	}

	mousepacket_t pkt;
	if (mouse_core_read(&pkt) != 0) {
		return -1;
	}

	size_t n = 0;
	do {
		memcpy((char*)buf + n, &pkt, sizeof(pkt));
		n += sizeof(pkt);
	} while (n + sizeof(pkt) <= len && mouse_core_try_read(&pkt) == 0);

	return (int)n;
}

static int mouse_dvc_ready(void* impl) {
	(void)impl;
	return mouse_core_ready();
}

static struct wait_queue* mouse_dvc_waitq(void* impl) {
	(void)impl;
	return mouse_core_waitq();
}

static const handle_ops_t mouse_dvc_ops = {
	.read = mouse_dvc_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = mouse_dvc_ready,
	.waitq = mouse_dvc_waitq,
	.close = op_not_supported_close,
};

void mouse_dvc_init(void) {
	registry_add("/dvc/mouse", INODE_DVC, nullptr, &mouse_dvc_ops);
}
