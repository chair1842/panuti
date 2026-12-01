/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef LOGD_LIB_H
#define LOGD_LIB_H

#include <stdarg.h>

#define LOGD_PIPE_PATH "/svc/log/in"
#define LOGD_RECORD_MAX 512

#define LOGD_LEVEL_DEBUG 'D'
#define LOGD_LEVEL_INFO 'I'
#define LOGD_LEVEL_WARN 'W'
#define LOGD_LEVEL_ERROR 'E'

// Open the logd pipe for writing.
int logd_open(void);

// Close a handle returned by logd_open().
int logd_close(int fd);

// Write a record with the given level, tag, and message.
int logd_write(int fd, char level, const char* tag, const char* message);

// Write a formatted record from a va_list.
int logd_vwritef(int fd, char level, const char* tag, const char* fmt, va_list args);

// Write a formatted record.
int logd_writef(int fd, char level, const char* tag, const char* fmt, ...);

// Write a debug record.
int logd_debug(int fd, const char* tag, const char* message);

// Write an info record.
int logd_info(int fd, const char* tag, const char* message);

// Write a warning record.
int logd_warn(int fd, const char* tag, const char* message);

// Write an error record.
int logd_error(int fd, const char* tag, const char* message);

// Write a formatted debug record.
int logd_debugf(int fd, const char* tag, const char* fmt, ...);

// Write a formatted info record.
int logd_infof(int fd, const char* tag, const char* fmt, ...);

// Write a formatted warning record.
int logd_warnf(int fd, const char* tag, const char* fmt, ...);

// Write a formatted error record.
int logd_errorf(int fd, const char* tag, const char* fmt, ...);

#endif
