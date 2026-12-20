/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINT_H
#define PINT_H

#include <stddef.h>
#include <sys/types.h>

typedef enum target_state {
	TARGSTATE_IDLE,
	TARGSTATE_FAILED,
	TARGSTATE_DONE,
	TARGSTATE_RUNNING,
	TARGSTATE_TERMINATED,
	TARGSTATE_SHUTDOWN
} target_state_t;

typedef enum target_kind {
	TARGKIND_NONE,
	TARGKIND_GROUP,
	TARGKIND_SERVICE,
	TARGKIND_MOUNT,
	TARGKIND_ONESHOT
} target_kind_t;

typedef enum srestart_type {
	SRESTART_NONE,
	SRESTART_NEVER,
	SRESTART_ONFAIL,
	SRESTART_ALWAYS
} srestart_type_t;

typedef enum targ_visitstate {
	VISIT_UNSEEN,
	VISIT_ACTIVE,
	VISIT_DONE
} targ_visitstate_t;

typedef struct target {
	char* name;
	target_kind_t kind;
	target_state_t state;

	char** requires;
	size_t require_count;

	char** wants;
	size_t want_count;

	char** dependents;
	size_t dependent_count;

	size_t remaining_dependencies;

	// service/oneshot only
	char* exec;
	char** argv;
	size_t argc;
	srestart_type_t srestart_type; // service only
	pid_t pid;
	uint32_t restart_delay_cs;
	uint32_t restart_failures;
	uint32_t next_restart_tick;
	
	// mount only
	char* dev;
	char* fstype;
	char* where;

	targ_visitstate_t visitstate;
} target_t;

#endif