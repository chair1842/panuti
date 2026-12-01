/* SPDX-License-Identifier: BSD-3-Clause */

#include "logd.h"

#include <panuti/handle.h>
#include <stdint.h>

static int64_t floor_div(int64_t a, int64_t b) {
	int64_t q = a / b;

	if ((a % b) != 0 && ((a < 0) != (b < 0))) {
		q--;
	}

	return q;
}

static void civil_from_days(int64_t days, int* year, int* month, int* day) {
	int64_t z = days + 719468;
	int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	unsigned doe = (unsigned)(z - era * 146097);
	unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int y = (int)(yoe + era * 400);
	unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	unsigned mp = (5 * doy + 2) / 153;
	unsigned d = doy - (153 * mp + 2) / 5 + 1;
	unsigned m = mp < 10 ? mp + 3 : mp - 9;

	*year = y + (m <= 2);
	*month = (int)m;
	*day = (int)d;
}

bool logd_clock_centis(int64_t* out) {
	int fd = handle_open("/dvc/time/clock");
	if (fd < 0) {
		return false;
	}

	char buf[32];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	handle_close(fd);
	if (n <= 0) {
		return false;
	}

	int64_t centis = 0;
	bool any = false;

	for (int i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++) {
		int digit = buf[i] - '0';
		if (centis > (INT64_MAX - digit) / 10) {
			return false;
		}

		centis = centis * 10 + digit;
		any = true;
	}

	if (!any) {
		return false;
	}

	*out = centis;
	return true;
}

void logd_split_centis(int64_t centis, logd_time_t* out) {
	int64_t seconds = floor_div(centis, 100);
	int64_t days = floor_div(seconds, 86400);
	int64_t rem = seconds - days * 86400;

	civil_from_days(days, &out->year, &out->month, &out->day);

	out->hour = (int)(rem / 3600);
	rem %= 3600;
	out->minute = (int)(rem / 60);
	out->second = (int)(rem % 60);
	out->centisecond = (int)(centis - seconds * 100);
	if (out->centisecond < 0) {
		out->centisecond += 100;
	}
}
