/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include "console.h"
#include <kernel/fbcon/fbcon.h>

static int console_write(void* impl, const void* buf, size_t len) {
	(void)impl;
	fbcon_write((const char*)buf, len);
	
	return (int)len;
}

static const handle_ops_t console_file_ops = {
	.read = op_not_supported_rw,
	.write = console_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.close = op_not_supported_close,
};

void console_register(void) {
	registry_add("/dvc/console", INODE_DVC, nullptr, &console_file_ops);
}