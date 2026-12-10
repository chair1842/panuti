/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_ATA_ATA_H
#define _KERNEL_ATA_ATA_H

// probe the ide buses and register every drive found
int ide_init(void);

// scan every probed drive slot for plain ata disks, register each one as
// /dvc/ide/N and publish its mbr partitions as /dvc/ide/NpM. call once, after
// ide_init() has probed the buses and after /dvc/ide exists
void ata_init(void);

#endif
