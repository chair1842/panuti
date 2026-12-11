/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef _PANUTI_SYSCALLSF_H
#define _PANUTI_SYSCALLSF_H

#include "panuti/dirent.h"
#include "panuti/inode_attr.h"
#include "syscall.h"
#include "syscallno.h"
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "procreate.h"
#include "panuti/blkinfo.h"
#include "panuti/mmap.h"

#if defined(__cplusplus)
extern "C" {
#endif

static inline int32_t panutisysf_write(int handle, const void* data, size_t size) {
	return panuti_syscall(SYSHANDLER_WRITE, (uint32_t)handle, (uint32_t)data, (uint32_t)size, 0);
}

static inline void panutisysf_exit(uint32_t code) {
	panuti_syscall(SYSHANDLER_EXIT, code, 0, 0, 0);
}

static inline int32_t panutisysf_open(const char* path) {
	return panuti_syscall(SYSHANDLER_OPEN, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_read(int handle, void* data, size_t size) {
	return panuti_syscall(SYSHANDLER_READ, (uint32_t)handle, (uint32_t)data, (uint32_t)size, 0);
}

static inline int32_t panutisysf_activate(int handle) {
	return panuti_syscall(SYSHANDLER_ACTIVATE, (uint32_t)handle, 0, 0, 0);
}

static inline int32_t panutisysf_close(int handle) {
	return panuti_syscall(SYSHANDLER_CLOSE, (uint32_t)handle, 0, 0, 0);
}

static inline int32_t panutisysf_mkdir(const char* path) {
	return panuti_syscall(SYSHANDLER_MKDIR, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_chdir(const char* path) {
	return panuti_syscall(SYSHANDLER_CHDIR, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_unlink(const char* path) {
	return panuti_syscall(SYSHANDLER_UNLINK, (uint32_t)path, 0, 0, 0);
}

static inline uint32_t panutisysf_getpid(void) {
	return (uint32_t)panuti_syscall(SYSHANDLER_GETPID, 0, 0, 0, 0);
}

static inline int32_t panutisysf_getcwd(char* buf, size_t len) {
	return panuti_syscall(SYSHANDLER_GETCWD, (uint32_t)buf, (uint32_t)len, 0, 0);
}

static inline void panutisysf_yield(void) {
	panuti_syscall(SYSHANDLER_YIELD, 0, 0, 0, 0);
}

static inline int32_t panutisysf_rename(const char* oldpath, const char* newpath) {
	return panuti_syscall(SYSHANDLER_RENAME, (uint32_t)oldpath, (uint32_t)newpath, 0, 0);
}

static inline int32_t panutisysf_link(const char* target, const char* newpath) {
	return panuti_syscall(SYSHANDLER_LINK, (uint32_t)target, (uint32_t)newpath, 0, 0);
}

static inline int32_t panutisysf_mount(
	const char* mountp, 
	const char* fstype, 
	const char* blkdev
) {
	return panuti_syscall(
		SYSHANDLER_MOUNT,
		(uint32_t)mountp,
		(uint32_t)fstype,
		(uint32_t)blkdev,
		0
	);
}

static inline int32_t panutisysf_unmount(const char* mountp) {
	return panuti_syscall(SYSHANDLER_UNMOUNT, (uint32_t)mountp, 0, 0, 0);
}

static inline int32_t panutisysf_pipe_create(const int* read_fd, const int* write_fd) {
	return panuti_syscall(SYSHANDLER_PIPE_CREATE, (uint32_t)read_fd, (uint32_t)write_fd, 0, 0);
}

static inline void panutisysf_nstream(int out[2]) {
	panuti_syscall(SYSHANDLER_NSTREAM, (uint32_t)out, 0, 0, 0);
}

static inline int32_t panutisysf_stream_read(int stream_no, void* buf, size_t len) {
	return panuti_syscall(
		SYSHANDLER_STREAM_READ,
		(uint32_t)stream_no,
		(uint32_t)buf,
		(uint32_t)len, 
		0
	);
}

static inline int32_t panutisysf_stream_write(int stream_no, const void* buf, size_t len) {
	return panuti_syscall(
		SYSHANDLER_STREAM_WRITE,
		(uint32_t)stream_no,
		(uint32_t)buf, 
		(uint32_t)len,
		0
	);
}

static inline pid_t panutisysf_procreate(const procreate_args_t* args) {
	return (pid_t)panuti_syscall(SYSHANDLER_PROCREATE, (uint32_t)args, 0, 0, 0);
}

static inline int32_t panutisysf_wait(const pid_t* pids, uint32_t count, int32_t* ec_out, pid_t* exit_pid) {
	return panuti_syscall(
		SYSHANDLER_WAIT,
		(uint32_t)pids,
		count,
		(uint32_t)ec_out,
		(uint32_t)exit_pid
	);
}

static inline int32_t panutisysf_readdir(int fd, dirent_entry_t* dirent_out) {
	return panuti_syscall(SYSHANDLER_READDIR, (uint32_t)fd, (uint32_t)dirent_out, 0, 0);
}

static inline int32_t panutisysf_stat(const char* path, dirent_entry_t* dirent_out) {
	return panuti_syscall(SYSHANDLER_STAT, (uint32_t)path, (uint32_t)dirent_out, 0, 0);
}

static inline int32_t panutisysf_nexist(const char* path) {
	return panuti_syscall(SYSHANDLER_NEXIST, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_mmapan(size_t len, int prot, void* addr_hint) {
	return panuti_syscall(SYSHANDLER_MMAPAN, (uint32_t)len, (uint32_t)prot, (uint32_t)addr_hint, 0);
}

static inline int32_t panutisysf_munmap(void* addr, size_t len) {
	return panuti_syscall(SYSHANDLER_MUNMAP, (uint32_t)addr, (uint32_t)len, 0, 0);
}

static inline int32_t panutisysf_resize(int fd, uint64_t* new_size) {
	return panuti_syscall(SYSHANDLER_RESIZE, (uint32_t)fd, (uint32_t)new_size, 0, 0);
}

static inline int32_t panutisysf_mkfile(const char* path) {
	return panuti_syscall(SYSHANDLER_MKFILE, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_seek(int fd, int64_t* offset, int whence) {
	return panuti_syscall(SYSHANDLER_SEEK, (uint32_t)fd, (uint32_t)offset, (uint32_t)whence, 0);
}

static inline int32_t panutisysf_sleep(int cs) {
	return panuti_syscall(SYSHANDLER_SLEEP, (uint32_t)cs, 0, 0, 0);
}

static inline int32_t panutisysf_settmsp(const char* path, inode_timestamp_t* timestamp, uint32_t mask) {
	return panuti_syscall(SYSHANDLER_SETTMSP, (uint32_t)path, (uint32_t)timestamp, mask, 0);
}

static inline int32_t panutisysf_sync(void) {
	return panuti_syscall(SYSHANDLER_SYNC, 0, 0, 0, 0);
}

static inline int32_t panutisysf_kill(pid_t pid) {
	return panuti_syscall(SYSHANDLER_KILL, (uint32_t)pid, 0, 0, 0);
}

static inline int32_t panutisysf_waitp(const pid_t* pids, uint32_t count, int32_t* ec_out, pid_t* exit_pid) {
	return panuti_syscall(
		SYSHANDLER_WAITP,
		(uint32_t)pids,
		count,
		(uint32_t)ec_out,
		(uint32_t)exit_pid
	);
}

static inline int32_t panutisysf_pwerop(uint32_t op, uint32_t magic) {
	return panuti_syscall(SYSHANDLER_PWEROP, op, magic, 0, 0);
}

static inline int32_t panutisysf_mkpipe(const char* path) {
	return panuti_syscall(SYSHANDLER_MKPIPE, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_hwait(const int* fds, uint32_t n, int32_t timeout_cs, uint32_t* which) {
	return panuti_syscall(
		SYSHANDLER_HWAIT,
		(uint32_t)fds,
		(uint32_t)which,
		n,
		(uint32_t)timeout_cs
	);
}

static inline int32_t panutisysf_mkpoint(const char* path) {
	return panuti_syscall(SYSHANDLER_MKPOINT, (uint32_t)path, 0, 0, 0);
}

static inline int32_t panutisysf_blkinfo(int fd, blkinfo_t* blkinfo_out) {
	return panuti_syscall(SYSHANDLER_BLKINFO, (uint32_t)fd, (uint32_t)blkinfo_out, 0, 0);
}

static inline int32_t panutisysf_hpath(int fd, char* buf, size_t len) {
	return panuti_syscall(SYSHANDLER_HPATH, (uint32_t)fd, (uint32_t)buf, (uint32_t)len, 0);
}

static inline int32_t panutisysf_spath(int streamno, bool is_out, char* buf, size_t len) {
	return panuti_syscall(SYSHANDLER_SPATH, (uint32_t)streamno, (uint32_t)is_out, (uint32_t)buf, (uint32_t)len);
}

static inline int32_t panutisysf_mmapf(size_t len, int prot, void* addr_hint, mmap_fd_t* mmap_fd) {
	return panuti_syscall(SYSHANDLER_MMAPF, (uint32_t)len, (uint32_t)prot, (uint32_t)addr_hint, (uint32_t)mmap_fd);
}

#if defined(__cplusplus)
}
#endif

#endif
