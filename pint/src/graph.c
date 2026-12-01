/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "graph.h"
#include "pint.h"
#include "runners.h"
#include "status.h"
#include "targetreg.h"
#include <stdlib.h>
#include <string.h>

typedef struct graph_build_context {
	bool ok;
} graph_build_context_t;

typedef struct graph_run_context {
	bool progressed;
} graph_run_context_t;

typedef struct graph_order {
	target_t** items;
	size_t count;
	size_t cap;
} graph_order_t;

static graph_order_t start_order;

static bool should_report(const target_t* target) {
	return target && target->name && target->kind != TARGKIND_GROUP && strcmp(target->name, "default") != 0;
}

static void start_order_clear(void) {
	free(start_order.items);
	start_order.items = NULL;
	start_order.count = 0;
	start_order.cap = 0;
}

static bool start_order_push(target_t* target) {
	if (!target) {
		return false;
	}

	for (size_t i = 0; i < start_order.count; i++) {
		if (start_order.items[i] == target) {
			return true;
		}
	}

	if (start_order.count == start_order.cap) {
		size_t next_cap = start_order.cap ? start_order.cap * 2 : 8;
		target_t** grown = realloc(start_order.items, next_cap * sizeof(*grown));
		if (!grown) {
			return false;
		}

		start_order.items = grown;
		start_order.cap = next_cap;
	}

	start_order.items[start_order.count++] = target;
	return true;
}

static void note_start_order(target_t* target) {
	if (should_report(target)) {
		(void)start_order_push(target);
	}
}

static void free_string_list(char** list) {
	if (!list) {
		return;
	}

	for (size_t i = 0; list[i]; i++) {
		free(list[i]);
	}

	free(list);
}

static bool string_list_contains(char** list, size_t count, const char* name) {
	for (size_t i = 0; i < count; i++) {
		if (strcmp(list[i], name) == 0) {
			return true;
		}
	}

	return false;
}

static void reset_target(target_t* target, void* context) {
	(void)context;

	target->state = TARGSTATE_IDLE;
	target->visitstate = VISIT_UNSEEN;
	target->pid = 0;
	target->remaining_dependencies = 0;

	free_string_list(target->dependents);
	target->dependents = NULL;
	target->dependent_count = 0;

	for (size_t i = 0; i < target->require_count; i++) {
		if (!string_list_contains(target->requires, i, target->requires[i])) {
			target->remaining_dependencies++;
		}
	}
}

static bool append_dependent(target_t* dependency, const char* name) {
	if (string_list_contains(dependency->dependents, dependency->dependent_count, name)) {
		return true;
	}

	char** dependents = realloc(dependency->dependents, (dependency->dependent_count + 2) * sizeof(*dependents));
	if (!dependents) {
		return false;
	}

	char* copy = strdup(name);
	if (!copy) {
		dependents[dependency->dependent_count] = NULL;
		dependency->dependents = dependents;
		return false;
	}

	dependency->dependents = dependents;
	dependents[dependency->dependent_count] = copy;
	dependents[dependency->dependent_count + 1] = NULL;
	dependency->dependent_count++;

	return true;
}

static void build_dependents(target_t* target, void* opaque) {
	graph_build_context_t* context = opaque;
	if (!context->ok) {
		return;
	}

	for (size_t i = 0; i < target->require_count; i++) {
		target_t* dependency = targetreg_find(target->requires[i]);
		if (!dependency) {
			context->ok = false;
			return;
		}

		if (!append_dependent(dependency, target->name)) {
			context->ok = false;
			return;
		}
	}
}

static bool scan_hard_graph(target_t* target) {
	if (!target) {
		return false;
	}

	if (target->visitstate == VISIT_DONE) {
		return true;
	}

	if (target->visitstate == VISIT_ACTIVE) {
		return false;
	}

	target->visitstate = VISIT_ACTIVE;

	for (size_t i = 0; i < target->require_count; i++) {
		if (!scan_hard_graph(targetreg_find(target->requires[i]))) {
			return false;
		}
	}

	target->visitstate = VISIT_DONE;
	return true;
}

static void mark_reachable(target_t* target) {
	if (!target || target->visitstate == VISIT_DONE) {
		return;
	}

	target->visitstate = VISIT_DONE;

	for (size_t i = 0; i < target->require_count; i++) {
		mark_reachable(targetreg_find(target->requires[i]));
	}

	for (size_t i = 0; i < target->want_count; i++) {
		mark_reachable(targetreg_find(target->wants[i]));
	}
}

bool graph_init(void) {
	graph_build_context_t context = { true };

	start_order_clear();
	targetreg_for_each(reset_target, NULL);
	targetreg_for_each(build_dependents, &context);

	if (!context.ok) {
		targetreg_for_each(reset_target, NULL);
		return false;
	}

	target_t* default_target = targetreg_find("default");
	if (!default_target || !scan_hard_graph(default_target)) {
		targetreg_reset_visitstates();
		return false;
	}

	targetreg_reset_visitstates();
	mark_reachable(default_target);
	targetreg_reset_visitstates();
	return true;
}

static void fail_target(target_t* target) {
	if (!target || target->visitstate == VISIT_ACTIVE) {
		return;
	}

	target->visitstate = VISIT_ACTIVE;
	target->state = TARGSTATE_FAILED;
	target->pid = 0;

	if (should_report(target)) {
		pint_target(target->name, false);
		note_start_order(target);
	}

	for (size_t i = 0; i < target->dependent_count; i++) {
		fail_target(targetreg_find(target->dependents[i]));
	}
}

static void satisfy_dependents(target_t* target) {
	for (size_t i = 0; i < target->dependent_count; i++) {
		target_t* dependent = targetreg_find(target->dependents[i]);
		if (dependent && dependent->state == TARGSTATE_IDLE && dependent->remaining_dependencies > 0) {
			dependent->remaining_dependencies--;
		}
	}
}

static void start_ready_target(target_t* target, void* opaque) {
	graph_run_context_t* context = opaque;
	if (target->visitstate != VISIT_DONE || target->state != TARGSTATE_IDLE || target->remaining_dependencies != 0) {
		return;
	}

	context->progressed = true;
	target->state = TARGSTATE_RUNNING;

	if (!runtarg_auto(target)) {
		fail_target(target);
		return;
	}

	if (should_report(target)) {
		pint_target(target->name, true);
		note_start_order(target);
	}

	satisfy_dependents(target);
}

static void check_unstarted(target_t* target, void* opaque) {
	bool* ok = opaque;
	if (target->visitstate == VISIT_DONE && target->state == TARGSTATE_IDLE) {
		*ok = false;
	}
}

bool graph_targ_start(void) {
	targetreg_reset_visitstates();

	target_t* default_target = targetreg_find("default");
	if (!default_target || !scan_hard_graph(default_target)) {
		targetreg_reset_visitstates();
		return false;
	}

	targetreg_reset_visitstates();
	mark_reachable(default_target);

	graph_run_context_t context = { false };
	while (true) {
		context.progressed = false;
		targetreg_for_each(start_ready_target, &context);
		if (!context.progressed) {
			break;
		}
	}

	bool ok = true;
	targetreg_for_each(check_unstarted, &ok);

	if (default_target->state == TARGSTATE_IDLE ||
		default_target->state == TARGSTATE_FAILED) {
		ok = false;
	}

	targetreg_reset_visitstates();
	return ok;
}

bool graph_targ_shutdown(void) {
	bool ok = true;

	for (size_t i = start_order.count; i > 0; i--) {
		target_t* target = start_order.items[i - 1];
		bool target_ok = shutdownt_auto(target);

		if (!target_ok) {
			ok = false;
		}

		pint_shutdown_target(target->name, target_ok);
		target->state = TARGSTATE_SHUTDOWN;
	}

	start_order_clear();
	return ok;
}
