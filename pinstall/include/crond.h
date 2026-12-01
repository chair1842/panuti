/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef CROND_H
#define CROND_H

#include <logd/logd.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct {
	bool star;
	uint8_t bits[64];
} cron_field_t;

typedef struct {
	cron_field_t minute;
	cron_field_t hour;
	cron_field_t dom;
	cron_field_t month;
	cron_field_t dow;
	char* command;
} cron_job_t;

typedef struct {
	int year;
	int month;
	int day;
	int hour;
	int minute;
	int second;
	int weekday;
} crond_time_t;

void crond_log(char level, const char* text);
void crond_logf(char level, const char* fmt, ...);
bool crond_clock_centis(int64_t* out);
void crond_split_centis(int64_t centis, crond_time_t* out);
bool crond_load_crontab(void);
void crond_jobs_clear(void);
const cron_job_t* crond_jobs(size_t* count);
bool crond_job_due(const cron_job_t* job, const crond_time_t* now);
bool crond_launch_job(const cron_job_t* job, pid_t* pid_out);

#endif
