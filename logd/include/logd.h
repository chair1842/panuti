/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef LOGD_H
#define LOGD_H

#include <stdbool.h>
#include <stdint.h>

#define LOGD_PIPE_PATH "/svc/log/in"
#define LOGD_LOG_PATH "/dkr/pda/log/messages"
#define LOGD_RECORD_MAX 512

typedef struct {
	int year;
	int month;
	int day;
	int hour;
	int minute;
	int second;
	int centisecond;
} logd_time_t;

void logd_log(const char* text);
void logd_logf(const char* fmt, ...);
bool logd_clock_centis(int64_t* out);
void logd_split_centis(int64_t centis, logd_time_t* out);

#endif
