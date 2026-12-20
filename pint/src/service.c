/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"
#include <panuti/errno.h>
#include <panuti/process.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <panuti/handle.h>
#include "targetreg.h"
#include "graph.h"

#define SERVICE_WAIT_MAX 64
#define SERVICE_RESTART_DELAY_CS 100
#define SERVICE_RESTART_DELAY_MAX_CS 3000

typedef struct service_record {
	target_t* target;
	pid_t pid;
	bool stopping;
	bool ready_notified;
	bool dependents_released;
	uint32_t alive_ticks;
} service_record_t;

static service_record_t* services;
static size_t service_count;
static size_t service_cap;
static uint32_t service_tick;

static service_record_t* find_record(target_t* target) {
	for (size_t i = 0; i < service_count; i++) {
		if (services[i].target == target) {
			return &services[i];
		}
	}
	
	return NULL;
}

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
	record->ready_notified = false;
	record->dependents_released = false;
	record->alive_ticks = 0;
	return record;
}

static void satisfy_dependents(target_t* target) {
	for (size_t i = 0; i < target->dependent_count; i++) {
		target_t* dependent = targetreg_find(target->dependents[i]);
		if (dependent && dependent->state == TARGSTATE_IDLE && dependent->remaining_dependencies > 0) {
			dependent->remaining_dependencies--;
		}
	}
}

static bool spawn_service(service_record_t* record) {
	target_t* target = record->target;
	if (!target || !target->exec || *target->exec == '\0') {
		pint_printf("pint: service '%s' has no exec\n", target && target->name ? target->name : "?");
		target->pid = 0;
		record->pid = 0;
		return false;
	}

	int in_fd = pint_tty_in();
	int out_fd = pint_tty_out();
	int* in_streams = in_fd >= 0 ? &in_fd : NULL;
	int* out_streams = out_fd >= 0 ? &out_fd : NULL;
	int in_count = in_fd >= 0 ? 1 : 0;
	int out_count = out_fd >= 0 ? 1 : 0;

	pid_t pid = procreate(
		target->exec,
		target->argv,
		(int)target->argc,
		in_streams, in_count,
		out_streams, out_count
	);
	
	if ((int32_t)pid < 0) {
		pint_printf("pint: failed to start service '%s'\n", target->name ? target->name : "?");
		target->pid = 0;
		record->pid = 0;
		return false;
	}

	record->pid = pid;
	record->ready_notified = false;
	record->alive_ticks = 0;
	target->pid = pid;
	target->state = TARGSTATE_RUNNING;
	return true;
}

bool runtarg_service(target_t* target) {
	if (!target || !target->exec || *target->exec == '\0') {
		pint_printf("pint: service '%s' has no exec\n", target && target->name ? target->name : "?");
		if (target) {
			target->state = TARGSTATE_FAILED;
		}
		
		return false;
	}

	service_record_t* record = find_record(target);
	if (!record) {
		record = add_service(target);
		if (!record) {
			pint_printf("pint: out of memory tracking service '%s'\n", target->name ? target->name : "?");
			target->state = TARGSTATE_FAILED;
			return false;
		}
	}

	record->stopping = false;
	record->ready_notified = false;
	record->alive_ticks = 0;
	target->restart_delay_cs = 0;
	target->restart_failures = 0;
	target->next_restart_tick = 0;

	if (!spawn_service(record)) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	return true;
}

static void mark_ready(service_record_t* record) {
	target_t* target = record->target;
	if (!target || target->state != TARGSTATE_RUNNING) {
		return;
	}

	target->restart_failures = 0;
	target->restart_delay_cs = 0;

	if (!record->ready_notified) {
		record->ready_notified = true;
		if (!record->dependents_released) {
			record->dependents_released = true;
			satisfy_dependents(target);
		}
	}
}

static void schedule_restart(service_record_t* record) {
	target_t* target = record->target;
	uint32_t delay = target->restart_delay_cs ? target->restart_delay_cs : SERVICE_RESTART_DELAY_CS;
	target->restart_delay_cs = delay < SERVICE_RESTART_DELAY_MAX_CS ? delay * 2 : SERVICE_RESTART_DELAY_MAX_CS;
	target->next_restart_tick = service_tick + delay;
}

static void try_restart_now(service_record_t* record) {
	target_t* target = record->target;
	if (!spawn_service(record)) {
		target->restart_failures++;
		pint_printf(
			"pint: service '%s' restart failed (%u)\n",
			target->name ? target->name : "?",
			(unsigned)target->restart_failures
		);
		
		schedule_restart(record);
		return;
	}

	target->state = TARGSTATE_RUNNING;
}

static bool should_restart(const target_t* target, int ec) {
	switch (target->srestart_type) {
		case SRESTART_ONFAIL:
			return ec != 0;
		case SRESTART_ALWAYS:
			return true;
		default:
			return false;
	}
}

static void maybe_restart(service_record_t* record, int ec) {
	target_t* target = record->target;
	if (!should_restart(target, ec)) {
		target->state = ec == 0 ? TARGSTATE_DONE : TARGSTATE_FAILED;
		return;
	}

	schedule_restart(record);
}

void service_supervise(void) {
	if (service_count == 0) {
		return;
	}

	service_tick++;

	for (size_t base = 0; base < service_count; base += SERVICE_WAIT_MAX) {
		pid_t pids[SERVICE_WAIT_MAX];
		service_record_t* records[SERVICE_WAIT_MAX];
		size_t n = 0;

		for (size_t i = base; i < service_count && n < SERVICE_WAIT_MAX; i++) {
			if (services[i].pid != 0) {
				pids[n] = services[i].pid;
				records[n] = &services[i];
				n++;
			}
		}

		if (n == 0) {
			continue;
		}

		while (n > 0) {
			int ec = 0;
			pid_t exited = 0;
			int rc = waitp_many(pids, (uint32_t)n, &ec, &exited);
			if (rc != PANUTIERRNO_PLAINSUCCESS) {
				break;
			}

			size_t idx = (size_t)-1;
			for (size_t i = 0; i < n; i++) {
				if (pids[i] == exited) {
					idx = i;
					break;
				}
			}
			
			if (idx == (size_t)-1) {
				break;
			}

			service_record_t* record = records[idx];
			record->pid = 0;
			record->target->pid = 0;

			if (record->stopping) {
				record->target->state = TARGSTATE_SHUTDOWN;
			} else {
				if (!record->ready_notified) {
					pint_printf(
						"pint: service '%s' exited before ready (ec=%d)\n",
						record->target->name ? record->target->name : "?",
						ec
					);
					
					graph_target_failed(record->target);
				} else {
					pint_printf(
						"pint: service '%s' exited (ec=%d)\n",
						record->target->name ? record->target->name : "?",
						ec
					);
					
					maybe_restart(record, ec);
				}
			}

			n--;
			pids[idx] = pids[n];
			records[idx] = records[n];
		}
	}

	for (size_t i = 0; i < service_count; i++) {
		service_record_t* record = &services[i];
		if (record->pid != 0 && !record->stopping) {
			record->alive_ticks++;
			if (record->alive_ticks >= 1) {
				mark_ready(record);
			}
		}
	}

	for (size_t i = 0; i < service_count; i++) {
		service_record_t* record = &services[i];
		target_t* target = record->target;
		if (record->stopping || record->pid != 0 || !target) {
			continue;
		}
		
		if (target->next_restart_tick == 0 || target->next_restart_tick > service_tick) {
			continue;
		}
		
		if (!should_restart(target, 1)) {
			target->next_restart_tick = 0;
			continue;
		}
		
		target->next_restart_tick = 0;
		try_restart_now(record);
	}
}

bool service_stop(target_t* target) {
	if (!target) {
		return false;
	}

	service_record_t* record = find_record(target);
	if (!record) {
		target->state = TARGSTATE_SHUTDOWN;
		target->pid = 0;
		return true;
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

	record->stopping = false;
	record->ready_notified = false;
	record->alive_ticks = 0;
	target->next_restart_tick = 0;
	target->state = TARGSTATE_SHUTDOWN;
	return true;
}

bool shutdownt_service(target_t* target) {
	return service_stop(target);
}

bool service_restart(target_t* target) {
	if (!target || target->kind != TARGKIND_SERVICE) {
		return false;
	}

	service_record_t* record = find_record(target);
	if (!record) {
		record = add_service(target);
		if (!record) {
			return false;
		}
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

	record->stopping = false;
	record->ready_notified = false;
	record->alive_ticks = 0;
	target->restart_delay_cs = 0;
	target->restart_failures = 0;
	target->next_restart_tick = 0;

	if (!spawn_service(record)) {
		target->state = TARGSTATE_FAILED;
		return false;
	}

	target->state = TARGSTATE_RUNNING;
	return true;
}
