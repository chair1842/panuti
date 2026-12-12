/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_ARCH_CC_H
#define _KERNEL_ARCH_CC_H

#include <stdint.h>
#include <kernel/kpanic.h>

#define BYTE_ORDER LITTLE_ENDIAN

#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_LIMITS_H 1

#define X8_F "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"

#define LWIP_PLATFORM_DIAG(x) do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) kpanic("lwip: %s\n", x)

uint32_t lwip_port_rand(void);
#define LWIP_RAND() lwip_port_rand()

#endif
