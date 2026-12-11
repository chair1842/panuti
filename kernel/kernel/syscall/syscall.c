/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/syscall/syscall.h>
#include <panuti/errno.h>
#include <panuti/syscall/syscallno.h>
#include <kernel/syscall/handlers.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>

syscall_handler_t syscall_handlers[256] = {
	[SYSHANDLER_WRITE] = syshandler_write,
	[SYSHANDLER_EXIT] = syshandler_exit,
	[SYSHANDLER_OPEN] = syshandler_open,
	[SYSHANDLER_READ] = syshandler_read,
	[SYSHANDLER_ACTIVATE] = syshandler_activate,
	[SYSHANDLER_CLOSE] = syshandler_close,
	[SYSHANDLER_MKDIR] = syshandler_mkdir,
	[SYSHANDLER_CHDIR] = syshandler_chdir,
	[SYSHANDLER_UNLINK] = syshandler_unlink,
	[SYSHANDLER_GETPID] = syshandler_getpid,
	[SYSHANDLER_GETCWD] = syshandler_getcwd,
	[SYSHANDLER_YIELD] = syshandler_yield,
	[SYSHANDLER_RENAME] = syshandler_rename,
	[SYSHANDLER_LINK] = syshandler_link,
	[SYSHANDLER_MOUNT] = syshandler_mount,
	[SYSHANDLER_UNMOUNT] = syshandler_unmount,
	[SYSHANDLER_PIPE_CREATE] = syshandler_pipe_create,
	[SYSHANDLER_NSTREAM] = syshandler_nstream,
	[SYSHANDLER_STREAM_READ] = syshandler_stream_read,
	[SYSHANDLER_STREAM_WRITE] = syshandler_stream_write,
	[SYSHANDLER_PROCREATE] = syshandler_procreate,
	[SYSHANDLER_WAIT] = syshandler_wait,
	[SYSHANDLER_READDIR] = syshandler_readdir,
	[SYSHANDLER_STAT] = syshandler_stat,
	[SYSHANDLER_NEXIST] = syshandler_nexist,
	[SYSHANDLER_MMAPAN] = syshandler_mmapan,
	[SYSHANDLER_MUNMAP] = syshandler_munmap,
	[SYSHANDLER_RESIZE] = syshandler_resize,
	[SYSHANDLER_MKFILE] = syshandler_mkfile,
	[SYSHANDLER_SEEK] = syshandler_seek,
	[SYSHANDLER_SLEEP] = syshandler_sleep,
	[SYSHANDLER_SETTMSP] = syshandler_settmsp,
	[SYSHANDLER_SYNC] = syshandler_sync,
	[SYSHANDLER_KILL] = syshandler_kill,
	[SYSHANDLER_WAITP] = syshandler_waitp,
	[SYSHANDLER_PWEROP] = syshandler_pwerop,
	[SYSHANDLER_MKPIPE] = syshandler_mkpipe,
	[SYSHANDLER_HWAIT] = syshandler_hwait,
	[SYSHANDLER_MKPOINT] = syshandler_mkpoint,
	[SYSHANDLER_BLKINFO] = syshandler_blkinfo,
	[SYSHANDLER_HPATH] = syshandler_hpath,
	[SYSHANDLER_SPATH] = syshandler_spath,
	[SYSHANDLER_MMAPF] = syshandler_mmapf,
};

int32_t syscall_dispatch(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
	if (num >= 256 || !syscall_handlers[num]) {
		return PANUTIERRNO_INVALIDSYSCALL;
	}

	int32_t ret = syscall_handlers[num](a1, a2, a3, a4);

	task_t* current = sched_current();
	if (current && current->kill_pending) {
		task_do_exit(TASK_KILL_EXIT_CODE);
	}

	return ret;
}