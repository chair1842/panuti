/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_RTL8139_H
#define _KERNEL_RTL8139_H

#include <stdbool.h>

#define RTL8139_VENDOR_ID 0x10EC
#define RTL8139_DEVICE_ID 0x8139
#define RTL8139_MAX_FRAME 1792

bool rtl8139_init(void);

#endif
