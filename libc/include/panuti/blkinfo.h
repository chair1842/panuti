/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_BLKINFO_H
#define _PANUTI_BLKINFO_H

#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

typedef struct blkinfo {
	uint32_t blksize;
	uint64_t blkcount;
} blkinfo_t;

#if defined(__cplusplus)
}
#endif

#endif