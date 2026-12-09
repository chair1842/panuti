/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_ARCH_I386_MTRR_H
#define _KERNEL_ARCH_I386_MTRR_H

#include <stdint.h>

int mtrr_wc_add(uint32_t phys, uint64_t size);

#endif
