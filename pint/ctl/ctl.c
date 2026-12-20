/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <pintctl.h>
#include <panuti/handle.h>
#include <stdbool.h>
#include <string.h>

static bool is_space(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static bool valid_target(const char* name) {
	if (!name || *name == '\0' || strlen(name) >= PINTCTL_NAME_MAX) {
		return false;
	}

	if (strcmp(name, "default") == 0) {
		return false;
	}

	for (const char* p = name; *p; p++) {
		if (is_space(*p)) {
			return false;
		}
	}

	return true;
}

static int write_all(int fd, const char* data, size_t len) {
	while (len > 0) {
		int wrote = handle_write(fd, data, len);
		if (wrote <= 0) {
			return -1;
		}

		data += wrote;
		len -= (size_t)wrote;
	}

	return 0;
}

static int send_target(const char* path, const char* name) {
	if (!valid_target(name)) {
		return -1;
	}

	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	int rc = write_all(fd, name, strlen(name));
	if (rc == 0) {
		rc = write_all(fd, "\n", 1);
	}

	handle_close(fd);
	return rc;
}

static int trigger_point(const char* path) {
	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	int rc = activate(fd);
	handle_close(fd);
	return rc == 0 ? 0 : -1;
}

int pintctl_start(const char* name) {
	return send_target(PINTCTL_START_PATH, name);
}

int pintctl_stop(const char* name) {
	return send_target(PINTCTL_STOP_PATH, name);
}

int pintctl_restart(const char* name) {
	return send_target(PINTCTL_RESTART_PATH, name);
}

int pintctl_reload(void) {
	return trigger_point(PINTCTL_RELOAD_PATH);
}
