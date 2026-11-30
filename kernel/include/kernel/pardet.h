/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_PARDET_H
#define _KERNEL_PARDET_H

int pardet_create_partitions(const char* blkdev);
void pardet_rescan(void);
void pardet_init(void);

#endif