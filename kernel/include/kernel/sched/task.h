/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_SCHED_TASK_H
#define _KERNEL_SCHED_TASK_H

#include <stdint.h>
#include <stddef.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <panuti/syscall/procreate.h>

struct point;
struct filemap_region;

#define TASK_KERNEL_STACK_PAGES 4
#define TASK_KERNEL_STACK_SIZE (TASK_KERNEL_STACK_PAGES * 4096)
#define TASK_USER_STACK_PAGES 4
#define TASK_USER_STACK_MAX_PAGES 256
#define TASK_USER_STACK_SIZE (TASK_USER_STACK_PAGES * 4096)
#define TASK_USER_CONTEXT_BYTES 32
#define MAX_STREAMS 16
#define TASK_NAME_MAX 64
#define TASK_CMDLINE_MAX 512

#define TASK_WAIT_MAX 64

#define TASK_KILL_EXIT_CODE 256

typedef uint32_t pid_t;

typedef enum task_state {
	TASK_NONE = 0,
	TASK_READY,
	TASK_RUNNING,
	TASK_BLOCKED,
	TASK_TERMINATED,
} task_state_t;

typedef struct fdtable {
	handle_t* table;
	uint32_t cap;
	uint8_t* openb; // stores as many bits as cap
} fdtable_t;

typedef struct task {
	uint32_t esp;
	uint32_t kernel_stack;
	uint32_t user_stack;
	void* addr_space;
	
	task_state_t state;
	
	pid_t pid;
	pid_t creator_pid;

	char name[TASK_NAME_MAX];
	char cmdline[TASK_CMDLINE_MAX];
	
	struct task* next;

	struct task* task_next;
	
	fdtable_t fdtable;
	
	inode_t* cwd;

	struct point* exit_point;

	handle_t in_streams[MAX_STREAMS];
	int no_in_streams;

	handle_t out_streams[MAX_STREAMS];
	int no_out_streams;
	
	uint32_t exit_code;
	pid_t wait_pids[TASK_WAIT_MAX];
	uint32_t wait_pid_count;
	
	int64_t wake_at;
	
	bool kill_pending;
	bool killable;
	
	struct filemap_region* maps;
} task_t;

typedef struct task_info {
	task_state_t state;
	uint32_t exit_code;
	pid_t pid_waiting_on;
	int64_t wake_at;
	
	int no_in_streams;
	int no_out_streams;
	
	uint32_t open_fds;
	
	char name[TASK_NAME_MAX];
	pid_t creator_pid;
	char cmdline[TASK_CMDLINE_MAX];
	
	uint32_t vm_pages;
	uint32_t rss_pages;
	uint32_t pt_pages;
	uint32_t kstack_pages;
	
	bool kill_pending;
} task_info_t;

task_t* task_create(void (*entry)(void));
task_t* task_create_user(void (*entry)(void));
task_t* task_create_frelf_user(const void* elf_data, size_t elf_size);
void task_switch_to(task_t* old, task_t* new);
void task_init_stack(task_t* t, void (*entry)(void));
void task_init_user_stack(task_t* t, void (*entry)(void), uint32_t user_esp);
void task_activate(task_t* task);
int task_build_user_argv_stack(
	const uint32_t* stack_pages,
	uint32_t stack_page_count,
	uint32_t stack_virt_top,
    char** argv,
    int argc,
    size_t max_bytes,
    uint32_t* out_esp
); 
pid_t task_procreate(task_t* caller, const procreate_args_t* args);
void task_wake_waiters(pid_t exited_pid);
void task_do_exit(uint32_t exit_code);
task_t* task_find(pid_t pid);
void task_wake_sleepers(int64_t now);
handle_t* task_return_hslot(uint32_t slot, task_t* task);
void task_set_cwd(task_t* task, inode_t* cwd);
void task_set_name(task_t* task, const char* name);
int task_get_info(pid_t pid, task_info_t* out);
int task_wait_any(const pid_t* pids, uint32_t count, int* exit_code_out, pid_t* exit_pid_out);

#endif
