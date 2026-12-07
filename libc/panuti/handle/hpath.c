/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>

int hpath(int fd, char* buf, size_t len) {
	return panutisysf_hpath(fd, buf, len);
}
