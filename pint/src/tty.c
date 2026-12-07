/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "runners.h"
#include <panuti/handle.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int tty_in_fd = -1;
static int tty_out_fd = -1;

static void copy_str(char* dst, size_t cap, const char* a, const char* b, const char* c) {
	size_t i = 0;
	while (*a && i + 1 < cap) {
		dst[i++] = *a++;
	}
	
	while (*b && i + 1 < cap) {
		dst[i++] = *b++;
	}
	
	while (*c && i + 1 < cap) {
		dst[i++] = *c++;
	}
	
	dst[i] = '\0';
}

static bool write_all_path(const char* path, const char* value) {
	int fd = handle_open(path);
	if (fd < 0) {
		return false;
	}

	size_t len = strlen(value);
	int n = handle_write(fd, value, len);
	handle_close(fd);

	return n == (int)len;
}

bool pint_tty_init(void) {
	int clone = handle_open("/tty/clone");
	if (clone < 0) {
		return false;
	}

	char num[16];
	int n = handle_read(clone, num, sizeof(num) - 1);
	if (n <= 0) {
		handle_close(clone);
		return false;
	}

	num[n] = '\0';

	char path[48];
	char in_path[48];
	char out_path[48];
	char mode_path[48];

	copy_str(path, sizeof(path), "/tty/", num, "/tty");
	copy_str(in_path, sizeof(in_path), "/tty/", num, "/in");
	copy_str(out_path, sizeof(out_path), "/tty/", num, "/out");
	copy_str(mode_path, sizeof(mode_path), "/tty/", num, "/mode");

	if (!write_all_path(in_path, "/dvc/kbd")) {
		handle_close(clone);
		return false;
	}
	if (!write_all_path(out_path, "/dvc/console")) {
		handle_close(clone);
		return false;
	}
	if (!write_all_path(mode_path, "cooked")) {
		handle_close(clone);
		return false;
	}

	tty_in_fd = handle_open(path);
	tty_out_fd = handle_open(path);

	if (tty_in_fd < 0 || tty_out_fd < 0) {
		if (tty_in_fd >= 0) {
			handle_close(tty_in_fd);
			tty_in_fd = -1;
		}
		
		if (tty_out_fd >= 0) {
			handle_close(tty_out_fd);
			tty_out_fd = -1;
		}
		
		handle_close(clone);
		return false;
	}

	handle_close(clone);
	return true;
}

int pint_tty_in(void) {
	return tty_in_fd;
}

int pint_tty_out(void) {
	return tty_out_fd;
}

static void pint_putc(char c, void* arg) {
	(void)arg;

	if (tty_out_fd >= 0) {
		handle_write(tty_out_fd, &c, 1);
	}
}

int pint_printf(const char* fmt, ...) {
	va_list ap;

	va_start(ap, fmt);
	int n = vfctprintf(pint_putc, NULL, fmt, ap);
	va_end(ap);

	return n;
}
