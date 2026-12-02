/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/blkinfo.h>
#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>
#include <stdio.h>
#include <panuti/stream.h>
#include <string.h>

static void format_size(unsigned long long bytes, char* buffer) {
	unsigned long long value;
	char* unit;
	unsigned long long divisor;

	if (bytes >= 1024ULL * 1024 * 1024) {
		divisor = 1024ULL * 1024 * 1024;
		unit = "GiB";
	} else if (bytes >= 1024ULL * 1024) {
		divisor = 1024ULL * 1024;
		unit = "MiB";
	} else if (bytes >= 1024) {
		divisor = 1024;
		unit = "KiB";
	} else {
		divisor = 1;
		unit = "B";
	}

	value = bytes / divisor;

	{
		char temp[32];
		int i = 0;
		int j = 0;

		if (value == 0)
			temp[i++] = '0';

		while (value > 0) {
			temp[i++] = '0' + (value % 10);
			value /= 10;
		}

		while (i > 0) {
			buffer[j++] = temp[--i];
		}

		buffer[j++] = ' ';

		while (*unit) {
			buffer[j++] = *unit++;
		}

		buffer[j] = '\0';
	}
}

int main(int argc, char** argv) {
	(void)argc;
	(void)argv;

	int devfd = handle_open("/dvc/pata/0");
	if (devfd < 0) {
		printf("pinstall: could not open /dvc/pata/0\n");
		return -1;
	}

	blkinfo_t info;
	if (panutisysf_blkinfo(devfd, &info) < 0) {
		handle_close(devfd);
		printf("pinstall: could not query block info on /dvc/pata/0\n");
		return -1;
	}

	unsigned long long blkcap = (unsigned long long)info.blkcount * info.blksize;
	char blkcapf[32];
	format_size(blkcap, blkcapf);

	if (blkcap < 42ULL * 1024 * 1024) {
		handle_close(devfd);
		printf("pinstall: hard disk provided (%s) is smaller than recommended amount of 42MiB\n", blkcapf);
		printf("pinstall: 42MiB is not the hard requirement and is relatively generous\n");
		printf("pinstall: But would you want ~35MiB taken and ~1MiB left?\n");
		return -1;
	}

	printf("PINSTALL - PANUTI INSTALLER\n\n");
	printf("Installing on: /dvc/pata/0\n");
	printf("Disk size: %s\n\n", blkcapf);
	printf("WARNING: ALL DATA WILL BE ERASED\n\n");
	printf("Type \"install\" to continue: ");

	char confirm[32];

	int n = stream_read(0, confirm, sizeof(confirm) - 1);
	if (n < 0) {
		handle_close(devfd);
		printf("pinstall: could not read in0\n");
		return -1;
	}

	confirm[n] = '\0';
	while (n > 0 && (confirm[n - 1] == '\n' || confirm[n - 1] == '\r')) {
		confirm[--n] = '\0';
	}

	if (strcmp(confirm, "install") != 0) {
		handle_close(devfd);
		return 0;
	}

	handle_close(devfd);
	return 0;
}
