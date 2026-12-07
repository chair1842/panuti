/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_SYSCALL_HANDLERS_PATH_COMMON_H
#define _KERNEL_SYSCALL_HANDLERS_PATH_COMMON_H

#include <kernel/handle/registry.h>
#include <stddef.h>

int build_inode_path(inode_t* node, char* buf, size_t len);

#endif
