/* SPDX-License-Identifier: BSD-3-Clause */

#include "crond.h"
#include <panuti/errno.h>
#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/stat.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CRONTAB_PATH "/dkr/pda/crontab"
#define TICK_CS 100

static pid_t* children;
static size_t child_count;
static size_t child_cap;

static int64_t floor_div(int64_t a, int64_t b) {
	int64_t q = a / b;

	if ((a % b) != 0 && ((a < 0) != (b < 0))) {
		q--;
	}

	return q;
}

static void log_putchar(char c, void* arg) {
	int fd = *(int*)arg;
	handle_write(fd, &c, 1);
}

static void log_text(int fd, const char* text) {
	while (*text) {
		log_putchar(*text++, &fd);
	}
}

void crond_logf(const char* fmt, ...) {
	int fd = handle_open("/dvc/console");
	if (fd < 0) {
		return;
	}

	log_text(fd, "crond: ");

	va_list args;
	va_start(args, fmt);
	vfctprintf(log_putchar, &fd, fmt, args);
	va_end(args);

	log_putchar('\n', &fd);
	handle_close(fd);
}

void crond_log(const char* text) {
	crond_logf("%s", text);
}

static bool child_add(pid_t pid) {
	if (child_count == child_cap) {
		size_t next = child_cap ? child_cap * 2 : 16;
		pid_t* grown = realloc(children, next * sizeof(*grown));
		if (!grown) {
			return false;
		}

		children = grown;
		child_cap = next;
	}

	children[child_count++] = pid;
	return true;
}

static void child_remove(size_t index) {
	memmove(&children[index], &children[index + 1], (child_count - index - 1) * sizeof(*children));
	child_count--;
}

static void reap_children(void) {
	for (size_t i = 0; i < child_count;) {
		int exit_code = 0;
		int32_t rc = waitp(children[i], &exit_code);

		if (rc == 0 || rc == (int32_t)PANUTIERRNO_NOTFOUND) {
			child_remove(i);
		} else {
			i++;
		}
	}
}

int main(void) {
	time_t crontab_mtime = 0;
	bool crontab_ready = false;
	bool have_minute = false;
	int64_t last_minute = 0;

	crond_log("started");

	for (;;) {
		reap_children();

		dirent_entry_t st;
		if (stat(CRONTAB_PATH, &st) != 0) {
			if (crontab_ready) {
				crond_jobs_clear();
				crontab_ready = false;
				crond_log("crontab disappeared");
			}

			sleep(1000);
			continue;
		}

		if (!crontab_ready || st.mtime != crontab_mtime) {
			crontab_mtime = st.mtime;
			crontab_ready = crond_load_crontab();

			size_t count = 0;
			crond_jobs(&count);

			if (crontab_ready) {
				crond_logf("loaded %zu jobs", count);
			} else {
				crond_log("could not load crontab");
			}
		}

		int64_t centis = 0;
		if (!crond_clock_centis(&centis)) {
			sleep(TICK_CS);
			continue;
		}

		int64_t minute = floor_div(centis, 6000);
		if (!have_minute) {
			last_minute = minute;
			have_minute = true;
			sleep(TICK_CS);
			continue;
		}

		if (minute < last_minute) {
			last_minute = minute;
			sleep(TICK_CS);
			continue;
		}

		if (minute == last_minute) {
			sleep(TICK_CS);
			continue;
		}

		crond_time_t now;
		crond_split_centis(centis, &now);

		size_t count = 0;
		const cron_job_t* jobs = crond_jobs(&count);

		for (size_t i = 0; i < count; i++) {
			if (!crond_job_due(&jobs[i], &now)) {
				continue;
			}

			pid_t pid = 0;
			if (!crond_launch_job(&jobs[i], &pid)) {
				crond_logf("could not launch %s", jobs[i].command);
				continue;
			}

			if (!child_add(pid)) {
				kill(pid);
				crond_log("could not track child");
				continue;
			}

			crond_logf("launched %s (pid %d)", jobs[i].command, pid);
		}

		last_minute = minute;
		sleep(TICK_CS);
	}

	return 0;
}
