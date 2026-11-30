/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_MOUSE_H
#define _PANUTI_MOUSE_H

#include <stdbool.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

typedef struct mousepacket {
	int16_t dx;
	int16_t dy;
	int8_t dz;
	bool left;
	bool right;
	bool middle;
	bool x_overflow;
	bool y_overflow;
} mousepacket_t;

#if defined(__cplusplus)
}
#endif

#endif
