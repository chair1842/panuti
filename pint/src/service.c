/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/errno.h>
#include <panuti/process.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <panuti/handle.h>

#define SERVICE_WAIT_MAX 64

typedef struct service_record {
	target_t* target;
	pid_t pid;
	bool stopping;
} service_record_t;

static service_record_t* services;
static size_t service_count;
static size_t service_cap;

static service_record_t* add_service(target_t* target) {
	if (service_count == service_cap) {
		size_t next_cap = service_cap ? service_cap * 2 : 8;
		service_record_t* grown = realloc(services, next_cap * sizeof(*grown));
		if (!grown) {
			return NULL;
		}

		services = grown;
		service_cap = next_cap;
	}

	service_record_t* record = &services[service_count++];
	record->target = target;
	record->pid = 0;
	record->stopping = false;
	return record;
}

static bool spawn_service(service_record_t* record) {
	target_t* target = record->target;
	if (!target || !target->exec || *target->exec == '\0') {
		return false;
	}

	int in_fd = pint_tty_in();
	int out_fd = pint_tty_out();
	int* in_streams = in_fd >= 0 ? &in_fd : NULL;
	int* out_streams = out_fd >= 0 ? &out_fd : NULL;
	int in_count = in_fd >= 0 ? 1 : 0;
	int out_count = out_fd >= 0 ? 1 : 0;

	pid_t pid = procreate(target->exec, target->argv, (int)target->argc, in_streams, in_count, out_streams, out_count);
	if ((int32_t)pid < 0) {
		target->state = TARGSTATE_FAILED;
		target->pid = 0;
		return false;
	}

	record->pid = pid;
	target->pid = pid;
	target->state = TARGSTATE_RUNNING;
	return true;
}

bool runtarg_service(target_t* target) {
	if (!target || !target->exec || *target->exec == '\0') {
		return false;
	}

	service_record_t* record = add_service(target);
	if (!record) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	return spawn_service(record);
}

void service_supervise(void) {
	if (service_count == 0) {
		return;
	}

	pid_t pids[SERVICE_WAIT_MAX];
	service_record_t* records[SERVICE_WAIT_MAX];
	size_t n = 0;

	for (size_t i = 0; i < service_count && n < SERVICE_WAIT_MAX; i++) {
		if (services[i].pid != 0) {
			pids[n] = services[i].pid;
			records[n] = &services[i];
			n++;
		}
	}

	if (n == 0) {
		return;
	}

	int ec = 0;
	pid_t exited = 0;
	int rc = waitp_many(pids, (uint32_t)n, &ec, &exited);
	if (rc != PANUTIERRNO_PLAINSUCCESS) {
		return;
	}

	service_record_t* record = NULL;
	for (size_t i = 0; i < n; i++) {
		if (records[i]->pid == exited) {
			record = records[i];
			break;
		}
	}

	if (!record) {
		return;
	}

	record->pid = 0;
	record->target->pid = 0;

	if (record->stopping) {
		record->target->state = TARGSTATE_SHUTDOWN;
		return;
	}

	bool restart = false;
	switch (record->target->srestart_type) {
		case SRESTART_ONFAIL:
			restart = ec != 0;
			break;
		case SRESTART_ALWAYS:
			restart = true;
			break;
		default:
			break;
	}

	if (restart) {
		spawn_service(record);
		return;
	}

	record->target->state = ec == 0 ? TARGSTATE_DONE : TARGSTATE_FAILED;
}

bool shutdownt_service(target_t* target) {
	if (!target) {
		return false;
	}

	for (size_t i = 0; i < service_count; i++) {
		service_record_t* record = &services[i];
		if (record->target != target) {
			continue;
		}

		record->stopping = true;

		if (record->pid != 0) {
			pid_t pid = record->pid;
			int ec = 0;
			kill(pid);
			wait(pid, &ec);
			record->pid = 0;
			target->pid = 0;
		}

		target->state = TARGSTATE_SHUTDOWN;
		return true;
	}

	target->state = TARGSTATE_SHUTDOWN;
	return true;
}
