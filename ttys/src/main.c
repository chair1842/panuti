/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/stream.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void usage(void) {
	printf("usage: ttys [--port N] [--baud RATE] [--shell PATH] [--inmode keypackets|ascii] [--no-shell]\n");
}

static bool write_all_path(const char* path, const char* value) {
	int fd = handle_open(path);
	if (fd < 0) {
		printf("ttys: open failed: %s\n", path);
		return false;
	}

	size_t len = strlen(value);
	int n = handle_write(fd, value, len);
	handle_close(fd);

	if (n != (int)len) {
		printf("ttys: write failed: %s (wrote %d/%d)\n", path, n, (int)len);
		return false;
	}

	return true;
}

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

static bool parse_uint(const char* s, unsigned* out) {
	if (!s || !*s) {
		return false;
	}

	unsigned v = 0;
	for (const char* p = s; *p; p++) {
		if (*p < '0' || *p > '9') {
			return false;
		}
		
		v = v * 10 + (unsigned)(*p - '0');
	}

	*out = v;
	return true;
}

int main(int argc, char** argv) {
	unsigned port = 0;
	const char* baud = NULL;
	const char* shell = "/dkr/usr/bin/pur";
	const char* inmode = "ascii";
	bool no_shell = false;

	for (int i = 1; i < argc; i++) {
		const char* arg = argv[i];

		if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
			usage();
			return 0;
		}

		if (strcmp(arg, "--no-shell") == 0) {
			no_shell = true;
			continue;
		}

		if (strcmp(arg, "--port") == 0) {
			if (i + 1 >= argc || !parse_uint(argv[i + 1], &port)) {
				printf("ttys: --port needs a number\n");
				return 1;
			}
			
			i++;
			continue;
		}

		if (strcmp(arg, "--baud") == 0) {
			if (i + 1 >= argc || !argv[i + 1][0]) {
				printf("ttys: --baud needs a value\n");
				return 1;
			}
			
			baud = argv[++i];
			continue;
		}

		if (strcmp(arg, "--shell") == 0) {
			if (i + 1 >= argc || !argv[i + 1][0]) {
				printf("ttys: --shell needs a path\n");
				return 1;
			}
			
			shell = argv[++i];
			continue;
		}

		if (strcmp(arg, "--inmode") == 0) {
			if (i + 1 >= argc || !argv[i + 1][0]) {
				printf("ttys: --inmode needs a value\n");
				return 1;
			}
			
			inmode = argv[++i];
			if (strcmp(inmode, "ascii") != 0 && strcmp(inmode, "keypackets") != 0) {
				printf("ttys: inmode must be 'ascii' or 'keypackets'\n");
				return 1;
			}
			
			continue;
		}

		printf("ttys: unknown argument: %s\n", arg);
		usage();
		return 1;
	}

	char port_num[16];
	{
		char tmp[16];
		unsigned v = port;
		size_t n = 0;
		if (v == 0) {
			tmp[n++] = '0';
		} else {
			while (v > 0 && n < sizeof(tmp)) {
				tmp[n++] = (char)('0' + (v % 10));
				v /= 10;
			}
		}
		
		for (size_t j = 0; j < n; j++) {
			port_num[j] = tmp[n - 1 - j];
		}
		
		port_num[n] = '\0';
	}

	char serial_data[64];
	char serial_baud[64];
	copy_str(serial_data, sizeof(serial_data), "/dvc/serial/", port_num, "/data");
	copy_str(serial_baud, sizeof(serial_baud), "/dvc/serial/", port_num, "/baud");

	int probe = handle_open(serial_data);
	if (probe < 0) {
		printf("ttys: could not open %s\n", serial_data);
		return 1;
	}
	
	handle_close(probe);

	if (baud) {
		if (!write_all_path(serial_baud, baud)) {
			printf("ttys: failed to set baud on %s\n", serial_baud);
			return 1;
		}
	}

	int clone = handle_open("/tty/clone");
	if (clone < 0) {
		printf("ttys: could not open /tty/clone\n");
		return 1;
	}

	char num[16];
	int n = handle_read(clone, num, sizeof(num) - 1);
	if (n <= 0) {
		handle_close(clone);
		printf("ttys: failed to allocate tty\n");
		return 1;
	}
	
	num[n] = '\0';

	char tty_path[48];
	char in_path[48];
	char out_path[48];
	char mode_path[48];
	char echo_path[48];
	char inmode_path[48];
	copy_str(tty_path, sizeof(tty_path), "/tty/", num, "/tty");
	copy_str(in_path, sizeof(in_path), "/tty/", num, "/in");
	copy_str(out_path, sizeof(out_path), "/tty/", num, "/out");
	copy_str(mode_path, sizeof(mode_path), "/tty/", num, "/mode");
	copy_str(echo_path, sizeof(echo_path), "/tty/", num, "/echo");
	copy_str(inmode_path, sizeof(inmode_path), "/tty/", num, "/inmode");

	if (!write_all_path(inmode_path, inmode)) {
		printf("ttys: failed to set tty inmode to %s\n", inmode);
		return 1;
	}
	
	if (!write_all_path(mode_path, "cooked")) {
		printf("ttys: failed to set tty mode\n");
		return 1;
	}
	
	if (!write_all_path(in_path, serial_data)) {
		printf("ttys: failed to set tty input to %s\n", serial_data);
		return 1;
	}
	
	if (!write_all_path(out_path, serial_data)) {
		printf("ttys: failed to set tty output to %s\n", serial_data);
		return 1;
	}

	(void)write_all_path(echo_path, "on");

	printf("ttys: tty%s -> %s (inmode=%s)", num, serial_data, inmode);
	if (baud) {
		printf(" (baud %s)", baud);
	}
	
	printf("\n");

	if (no_shell) {
		printf("ttys: tty is ready; --no-shell requested\n");
		return 0;
	}

	int tty_fd = handle_open(tty_path);
	if (tty_fd < 0) {
		printf("ttys: could not open %s\n", tty_path);
		return 1;
	}

	int in_streams[1] = { tty_fd };
	int out_streams[1] = { tty_fd };
	pid_t pid = procreate(shell, NULL, 0, in_streams, 1, out_streams, 1);
	if ((int32_t)pid < 0) {
		printf("ttys: failed to start shell '%s'\n", shell);
		handle_close(tty_fd);
		return 1;
	}

	printf("ttys: started shell '%s' (pid %d) on /tty/%s\n", shell, (int)pid, num);
	handle_close(tty_fd);

	int ec = 0;
	int rc = wait(pid, &ec);
	if (rc != 0) {
		printf("ttys: wait failed for shell\n");
		return 1;
	}

	printf("ttys: shell exited with code %d\n", ec);
	return ec == 0 ? 0 : 1;
}
