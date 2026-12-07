/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>

int spath(int streamno, int is_out, char* buf, size_t len) {
	return panutisysf_spath(streamno, is_out, buf, len);
}
