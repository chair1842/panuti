/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/rtc.h>
#include <kernel/timer.h>
#include <lwip/sys.h>
#include <stdint.h>
#include <stdlib.h>

static uint32_t rand_state;

u32_t sys_now(void) {
	return (u32_t)(timer_get_ticks() * 1000 / TIMER_FREQ);
}

uint32_t lwip_port_rand(void) {
	if (rand_state == 0) {
		rand_state = ((uint32_t)rtc_cur_timestamp() ^ (uint32_t)timer_get_ticks()) | 1u;
	}

	rand_state ^= rand_state << 13;
	rand_state ^= rand_state >> 17;
	rand_state ^= rand_state << 5;

	return rand_state;
}

int atoi(const char* str) {
	int value = 0;

	while (*str >= '0' && *str <= '9') {
		value = value * 10 + (*str++ - '0');
	}

	return value;
}
