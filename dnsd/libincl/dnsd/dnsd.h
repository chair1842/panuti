/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef DNSD_LIB_H
#define DNSD_LIB_H

#define DNSD_PIPE_PATH "/svc/dns/in"
#define DNSD_REPLY_DIR "/svc/dns/reply"

#define DNSD_NAME_MAX 253
#define DNSD_IP_MAX 16

#define DNSD_OK 0
#define DNSD_ERR_BADNAME -1
#define DNSD_ERR_NXDOMAIN -2
#define DNSD_ERR_SERVFAIL -3
#define DNSD_ERR_TIMEOUT -4
#define DNSD_ERR_NOSERVER -5
#define DNSD_ERR_UNAVAILABLE -6

int dnsd_resolve(const char* name, char ip_out[DNSD_IP_MAX]);
const char* dnsd_strerror(int err);

#endif
