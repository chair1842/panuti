/* SPDX-License-Identifier: BSD-3-Clause */

#include "crond.h"

#include <limits.h>
#include <panuti/handle.h>
#include <panuti/process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CRONTAB_PATH "/dkr/pda/crontab"
#define PUR_PATH "/dkr/usr/bin/pur"

typedef enum {
	LINE_SKIP,
	LINE_OK,
	LINE_BAD
} line_result_t;

static const char* const MONTH_NAMES[] = {
	"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
	"JUL", "AUG", "SEP", "OCT", "NOV", "DEC",
};

static const char* const DAY_NAMES[] = {
	"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT",
};

static cron_job_t* jobs;
static size_t job_count;
static size_t job_cap;

static bool is_space(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static int lower_char(int c) {
	if (c >= 'A' && c <= 'Z') {
		return c + ('a' - 'A');
	}

	return c;
}

static bool parse_number(const char* s, size_t len, int* out) {
	if (len == 0) {
		return false;
	}

	int value = 0;
	for (size_t i = 0; i < len; i++) {
		if (s[i] < '0' || s[i] > '9') {
			return false;
		}

		int digit = s[i] - '0';
		if (value > (INT_MAX - digit) / 10) {
			return false;
		}

		value = value * 10 + digit;
	}

	*out = value;
	return true;
}

static bool parse_name(const char* s, size_t len, const char* const* names, int count, int offset, int* out) {
	for (int i = 0; i < count; i++) {
		const char* name = names[i];
		size_t name_len = strlen(name);
		if (name_len != len) {
			continue;
		}

		bool match = true;
		for (size_t j = 0; j < len; j++) {
			if (lower_char((unsigned char)s[j]) != lower_char((unsigned char)name[j])) {
				match = false;
				break;
			}
		}

		if (match) {
			*out = i + offset;
			return true;
		}
	}

	return false;
}

static bool parse_value(const char* s, size_t len, int min, int max, const char* const* names, int name_count, int name_offset, bool days, int* out) {
	if (len == 1 && s[0] == '*') {
		*out = -1;
		return true;
	}

	if (names && parse_name(s, len, names, name_count, name_offset, out)) {
		return *out >= min && *out < max;
	}

	if (!parse_number(s, len, out)) {
		return false;
	}

	return *out >= min && *out < max && (!days || *out <= 7);
}

static bool set_bits(cron_field_t* field, int start, int end, int step, bool days) {
	for (int value = start; value <= end; value += step) {
		int stored = value;
		if (days && stored == 7) {
			stored = 0;
		}

		if (stored < 0 || stored >= (int)(sizeof(field->bits) / sizeof(field->bits[0]))) {
			return false;
		}

		field->bits[stored] = true;
	}

	return true;
}

static bool parse_item(const char* s, size_t len, cron_field_t* field, int min, int max, const char* const* names, int name_count, int name_offset, bool days) {
	size_t range_len = len;
	int step = 1;
	size_t slash = len;

	for (size_t i = 0; i < len; i++) {
		if (s[i] == '/') {
			slash = i;
			range_len = i;
			break;
		}
	}

	if (slash != len) {
		const char* step_text = s + slash + 1;
		size_t step_len = len - slash - 1;
		if (!parse_number(step_text, step_len, &step) || step <= 0 || step > max) {
			return false;
		}
	}

	int start = 0;
	int end = 0;
	bool star = range_len == 1 && s[0] == '*';

	if (star) {
		start = min;
		end = max - 1;
		field->star = step == 1;
	} else {
		size_t dash = range_len;
		for (size_t i = 0; i < range_len; i++) {
			if (s[i] == '-') {
				dash = i;
				break;
			}
		}

		if (dash != range_len) {
			if (!parse_value(s, dash, min, max, names, name_count, name_offset, days, &start) ||
				!parse_value(s + dash + 1, range_len - dash - 1, min, max, names, name_count, name_offset, days, &end) ||
				start < 0 || end < 0 || end < start) {
				return false;
			}
		} else {
			if (!parse_value(s, range_len, min, max, names, name_count, name_offset, days, &start) || start < 0) {
				return false;
			}

			end = step > 1 ? max - 1 : start;
		}
	}

	return set_bits(field, start, end, step, days);
}

static bool parse_field(const char* s, cron_field_t* out, int min, int max, const char* const* names, int name_count, int name_offset, bool days) {
	memset(out, 0, sizeof(*out));

	size_t len = strlen(s);
	if (len == 0) {
		return false;
	}

	size_t pos = 0;
	while (pos < len) {
		size_t end = pos;
		while (end < len && s[end] != ',') {
			end++;
		}

		if (!parse_item(s + pos, end - pos, out, min, max, names, name_count, name_offset, days)) {
			return false;
		}

		if (end == len) {
			break;
		}

		pos = end + 1;
		if (pos == len) {
			return false;
		}
	}

	return true;
}

static bool field_full(const cron_field_t* field, int first, int count) {
	for (int value = first; value < first + count; value++) {
		if (!field->bits[value]) {
			return false;
		}
	}

	return true;
}

static char* dupn(const char* s, size_t len) {
	char* out = malloc(len + 1);
	if (!out) {
		return NULL;
	}

	memcpy(out, s, len);
	out[len] = '\0';
	return out;
}

static void free_job(cron_job_t* job) {
	free(job->command);
	memset(job, 0, sizeof(*job));
}

static line_result_t parse_line(char* line, cron_job_t* out) {
	char* cursor = line;
	while (*cursor && is_space(*cursor)) {
		cursor++;
	}

	if (*cursor == '\0' || *cursor == '#') {
		return LINE_SKIP;
	}

	char* fields[5];
	for (size_t i = 0; i < 5; i++) {
		fields[i] = cursor;
		while (*cursor && !is_space(*cursor)) {
			cursor++;
		}

		if (*cursor == '\0') {
			return LINE_BAD;
		}

		*cursor++ = '\0';
		while (*cursor && is_space(*cursor)) {
			cursor++;
		}
	}

	char* command = cursor;
	char* end = command + strlen(command);
	while (end > command && is_space(end[-1])) {
		end--;
	}

	*end = '\0';
	if (command[0] == '\0') {
		return LINE_BAD;
	}

	cron_job_t job;
	memset(&job, 0, sizeof(job));

	if (!parse_field(fields[0], &job.minute, 0, 60, NULL, 0, 0, false) ||
		!parse_field(fields[1], &job.hour, 0, 24, NULL, 0, 0, false) ||
		!parse_field(fields[2], &job.dom, 1, 32, NULL, 0, 0, false) ||
		!parse_field(fields[3], &job.month, 1, 13, MONTH_NAMES, 12, 1, false) ||
		!parse_field(fields[4], &job.dow, 0, 8, DAY_NAMES, 7, 0, true)) {
		free_job(&job);
		return LINE_BAD;
	}

	job.command = dupn(command, strlen(command));
	if (!job.command) {
		free_job(&job);
		return LINE_BAD;
	}

	*out = job;
	return LINE_OK;
}

static bool reserve_jobs(size_t need) {
	if (need <= job_cap) {
		return true;
	}

	size_t next = job_cap ? job_cap : 8;
	while (next < need) {
		if (next > (size_t)-1 / 2) {
			return false;
		}
		next *= 2;
	}

	cron_job_t* grown = realloc(jobs, next * sizeof(*grown));
	if (!grown) {
		return false;
	}

	jobs = grown;
	job_cap = next;
	return true;
}

void crond_jobs_clear(void) {
	for (size_t i = 0; i < job_count; i++) {
		free_job(&jobs[i]);
	}

	job_count = 0;
}

bool crond_load_crontab(void) {
	crond_jobs_clear();

	FILE* file = fopen(CRONTAB_PATH, "r");
	if (!file) {
		return false;
	}

	char* text = NULL;
	size_t len = 0;
	size_t cap = 0;
	bool ok = true;

	for (;;) {
		if (len + 1 >= cap) {
			size_t next = cap ? cap * 2 : 4096;
			char* grown = realloc(text, next);
			if (!grown) {
				ok = false;
				break;
			}

			text = grown;
			cap = next;
		}

		size_t n = fread(text + len, 1, cap - len - 1, file);
		if (ferror(file)) {
			ok = false;
			break;
		}

		if (n == 0) {
			break;
		}

		len += n;
	}

	fclose(file);

	if (!ok) {
		free(text);
		return false;
	}

	text[len] = '\0';

	char* cursor = text;
	size_t lineno = 0;

	while (cursor < text + len) {
		char* line_end = cursor;
		while (line_end < text + len && *line_end != '\n') {
			line_end++;
		}

		bool has_newline = line_end < text + len;
		if (has_newline) {
			*line_end = '\0';
		}

		lineno++;
		cron_job_t job;
		memset(&job, 0, sizeof(job));
		line_result_t result = parse_line(cursor, &job);

		if (result == LINE_BAD) {
			crond_logf(LOGD_LEVEL_WARN, "bad crontab line %zu", lineno);
		} else if (result == LINE_OK) {
			if (!reserve_jobs(job_count + 1)) {
				free_job(&job);
				ok = false;
				break;
			}

			jobs[job_count++] = job;
		}

		if (!has_newline) {
			break;
		}

		cursor = line_end + 1;
	}

	free(text);
	return ok;
}

const cron_job_t* crond_jobs(size_t* count) {
	if (count) {
		*count = job_count;
	}

	return jobs;
}

bool crond_job_due(const cron_job_t* job, const crond_time_t* now) {
	if (!job || !now) {
		return false;
	}

	if (!job->minute.bits[now->minute] || !job->hour.bits[now->hour] || !job->month.bits[now->month]) {
		return false;
	}

	bool dom = job->dom.bits[now->day];
	bool dow = job->dow.bits[now->weekday];
	bool dom_restricted = !field_full(&job->dom, 1, 31);
	bool dow_restricted = !field_full(&job->dow, 0, 7);

	if (dom_restricted && dow_restricted) {
		return dom || dow;
	}

	if (dom_restricted) {
		return dom;
	}

	if (dow_restricted) {
		return dow;
	}

	return true;
}

bool crond_launch_job(const cron_job_t* job, pid_t* pid_out) {
	if (!job || !job->command || !pid_out) {
		return false;
	}

	char* argv[] = {"pur", "-c", job->command, NULL};
	pid_t pid = procreate(PUR_PATH, argv, 3, NULL, 0, NULL, 0);
	if ((int32_t)pid < 0) {
		return false;
	}

	*pid_out = pid;
	return true;
}
