/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/block/block.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/sched/sched.h>
#include <kernel/mem/usr.h>
#include <panuti/blkinfo.h>
#include <panuti/errno.h>
#include <stdint.h>

int32_t syshandler_blkinfo(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    (void)a3; (void)a4;
    int fd = (int)a1;
    blkinfo_t* user_blkinfo = (blkinfo_t*)a2;

    if (!kernel_usrptr_verify(user_blkinfo, sizeof(blkinfo_t))) {
        return PANUTIERRNO_INVALIDADDR;
    }

    task_t* t = sched_current();
    if (!t) {
        return PANUTIERRNO_PLAINERR;
    }

    handle_t* h = task_return_hslot((uint32_t)fd, t);
    if (!h) {
        return PANUTIERRNO_BADFD;
    }

    if (h->type != INODE_BLOCK || !h->inode) {
        return PANUTIERRNO_INVALIDARG;
    }

    block_dev_t* dev = (block_dev_t*)h->inode->impl;
    if (!dev) {
        return PANUTIERRNO_PLAINERR;
    }

    blkinfo_t info = {
        .blksize = dev->block_size,
        .blkcount = dev->block_count,
    };

    *user_blkinfo = info;

    return PANUTIERRNO_PLAINSUCCESS;
}
