/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "graph.h"
#include "pint.h"
#include "runners.h"
#include "status.h"
#include "targetreg.h"
#include <stdlib.h>
#include <string.h>
#include <panuti/process.h>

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

static bool name_seen(const target_t* target, const char* name, size_t require_index, size_t want_index) {
	for (size_t i = 0; i < require_index; i++) {
		if (strcmp(target->requires[i], name) == 0) {
			return true;
		}
	}
	
	for (size_t i = 0; i < want_index; i++) {
		if (strcmp(target->wants[i], name) == 0) {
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
	target->restart_delay_cs = 0;
	target->restart_failures = 0;
	target->next_restart_tick = 0;

	free_string_list(target->dependents);
	target->dependents = NULL;
	target->dependent_count = 0;
}

static void reset_target_for_reload(target_t* target, void* context) {
	(void)context;

	if (target->state != TARGSTATE_RUNNING) {
		if (target->state != TARGSTATE_DONE) {
			target->state = TARGSTATE_IDLE;
		}
		
		target->pid = 0;
		target->restart_delay_cs = 0;
		target->restart_failures = 0;
		target->next_restart_tick = 0;
	}

	target->visitstate = VISIT_UNSEEN;
	target->remaining_dependencies = 0;
}

static void clear_dependents(target_t* target, void* context) {
	(void)context;
	free_string_list(target->dependents);
	target->dependents = NULL;
	target->dependent_count = 0;
}

static void compute_dependencies(target_t* target, void* context) {
	(void)context;

	if (target->visitstate != VISIT_DONE) {
		return;
	}

	target->remaining_dependencies = 0;

	for (size_t i = 0; i < target->require_count; i++) {
		if (!name_seen(target, target->requires[i], i, 0)) {
			target->remaining_dependencies++;
		}
	}
	
	for (size_t i = 0; i < target->want_count; i++) {
		if (name_seen(target, target->wants[i], target->require_count, i)) {
			continue;
		}
		
		target_t* dep = targetreg_find(target->wants[i]);
		if (dep && dep->visitstate == VISIT_DONE) {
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

	if (target->visitstate != VISIT_DONE) {
		return;
	}

	for (size_t i = 0; i < target->require_count; i++) {
		target_t* dependency = targetreg_find(target->requires[i]);
		if (!dependency) {
			pint_printf(
				"pint: target '%s' requires missing '%s'\n",
				target->name ? target->name : "?",
				target->requires[i]
			);
			
			context->ok = false;
			return;
		}

		if (!append_dependent(dependency, target->name)) {
			pint_printf(
				"pint: out of memory wiring dependency '%s' -> '%s'\n",
				dependency->name ? dependency->name : "?",
				target->name ? target->name : "?"
			);
			
			context->ok = false;
			return;
		}
	}

	for (size_t i = 0; i < target->want_count; i++) {
		target_t* dependency = targetreg_find(target->wants[i]);
		if (!dependency || dependency->visitstate != VISIT_DONE) {
			continue;
		}
		
		if (string_list_contains(target->requires, target->require_count, target->wants[i])) {
			continue;
		}

		if (!append_dependent(dependency, target->name)) {
			pint_printf(
				"pint: out of memory wiring want '%s' -> '%s'\n",
				dependency->name ? dependency->name : "?",
				target->name ? target->name : "?"
			);
			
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
		pint_printf("pint: dependency cycle involving '%s'\n", target->name ? target->name : "?");
		return false;
	}

	target->visitstate = VISIT_ACTIVE;

	for (size_t i = 0; i < target->require_count; i++) {
		target_t* dep = targetreg_find(target->requires[i]);
		if (!dep) {
			pint_printf(
				"pint: target '%s' requires missing '%s'\n",
				target->name ? target->name : "?",
				target->requires[i]
			);
			
			return false;
		}
		
		if (!scan_hard_graph(dep)) {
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

static bool graph_build_locked(bool preserve_runtime) {
	graph_build_context_t context = { true };

	targetreg_for_each(clear_dependents, NULL);
	if (preserve_runtime) {
		targetreg_for_each(reset_target_for_reload, NULL);
	} else {
		targetreg_for_each(reset_target, NULL);
	}

	target_t* default_target = targetreg_find("default");
	if (!default_target) {
		pint_printf("pint: missing default target\n");
		return false;
	}

	targetreg_reset_visitstates();
	mark_reachable(default_target);

	targetreg_for_each(build_dependents, &context);
	if (!context.ok) {
		targetreg_reset_visitstates();
		if (!preserve_runtime) {
			targetreg_for_each(reset_target, NULL);
		}
		
		return false;
	}

	targetreg_for_each(compute_dependencies, NULL);

	targetreg_reset_visitstates();
	if (!scan_hard_graph(default_target)) {
		targetreg_reset_visitstates();
		if (!preserve_runtime) {
			targetreg_for_each(reset_target, NULL);
		}
		
		return false;
	}

	targetreg_reset_visitstates();
	mark_reachable(default_target);
	targetreg_reset_visitstates();
	return true;
}

bool graph_init(void) {
	start_order_clear();
	return graph_build_locked(false);
}

bool graph_reload(void) {
	return graph_build_locked(true);
}

static bool requires_name(const target_t* target, const char* name) {
	for (size_t i = 0; i < target->require_count; i++) {
		if (strcmp(target->requires[i], name) == 0) {
			return true;
		}
	}
	
	return false;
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
		target_t* dependent = targetreg_find(target->dependents[i]);
		if (!dependent) {
			continue;
		}
		
		if (requires_name(dependent, target->name)) {
			fail_target(dependent);
		} else if (dependent->state == TARGSTATE_IDLE && dependent->remaining_dependencies > 0) {
			dependent->remaining_dependencies--;
		}
	}
}

static void clear_visit(target_t* target, void* context) {
	(void)context;
	target->visitstate = VISIT_UNSEEN;
}

void graph_target_failed(target_t* target) {
	if (!target) {
		return;
	}
	
	targetreg_for_each(clear_visit, NULL);
	fail_target(target);
	targetreg_reset_visitstates();
	
	{
		target_t* def = targetreg_find("default");
		if (def) {
			mark_reachable(def);
		}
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
	if (
		target->visitstate != VISIT_DONE ||
		target->state != TARGSTATE_IDLE ||
		target->remaining_dependencies != 0
	) {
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

	if (target->kind == TARGKIND_SERVICE) {
		return;
	}

	satisfy_dependents(target);
}

static void check_unstarted(target_t* target, void* opaque) {
	bool* ok = opaque;
	if (target->visitstate == VISIT_DONE && target->state == TARGSTATE_IDLE) {
		*ok = false;
	}
}

static void has_blocker(target_t* target, void* opaque) {
	bool* blocked = opaque;
	if (*blocked) {
		return;
	}
	if (target->visitstate != VISIT_DONE) {
		return;
	}
	if (target->state == TARGSTATE_IDLE || target->state == TARGSTATE_RUNNING) {
		*blocked = true;
	}
}

static void fail_unstarted(target_t* target, void* context) {
	(void)context;
	if (target->visitstate == VISIT_DONE && target->state == TARGSTATE_IDLE) {
		pint_printf("pint: target '%s' could not be started (unmet deps)\n", target->name ? target->name : "?");
		fail_target(target);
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

	while (default_target->state != TARGSTATE_DONE && default_target->state != TARGSTATE_FAILED) {
		graph_run_context_t context = { false };
		targetreg_for_each(start_ready_target, &context);

		service_supervise();

		bool blocked = false;
		targetreg_for_each(has_blocker, &blocked);

		if (!context.progressed && !blocked) {
			break;
		}

		if (!context.progressed) {
			sleep(10);
		}
	}

	targetreg_reset_visitstates();
	mark_reachable(default_target);
	targetreg_for_each(fail_unstarted, NULL);

	bool ok = true;
	targetreg_for_each(check_unstarted, &ok);

	if (default_target->state == TARGSTATE_IDLE || default_target->state == TARGSTATE_FAILED) {
		ok = false;
	}

	targetreg_reset_visitstates();
	return ok;
}

static bool start_one(target_t* target) {
	if (!target) {
		return false;
	}
	
	if (target->state == TARGSTATE_RUNNING || target->state == TARGSTATE_DONE) {
		return true;
	}

	if (target->state == TARGSTATE_FAILED || target->state == TARGSTATE_SHUTDOWN || target->state == TARGSTATE_TERMINATED) {
		target->state = TARGSTATE_IDLE;
		target->pid = 0;
		target->restart_delay_cs = 0;
		target->restart_failures = 0;
		target->next_restart_tick = 0;
	}

	for (size_t i = 0; i < target->require_count; i++) {
		target_t* dep = targetreg_find(target->requires[i]);
		if (!dep) {
			pint_printf("pint: target '%s' requires missing '%s'\n", target->name ? target->name : "?", target->requires[i]);
			return false;
		}
		
		if (dep->state == TARGSTATE_RUNNING || dep->state == TARGSTATE_DONE) {
			continue;
		}
		
		if (!start_one(dep)) {
			return false;
		}
	}

	if (target->state == TARGSTATE_RUNNING || target->state == TARGSTATE_DONE) {
		return true;
	}

	target->state = TARGSTATE_RUNNING;
	target->pid = 0;
	if (!runtarg_auto(target)) {
		if (target->kind != TARGKIND_SERVICE) {
			target->state = TARGSTATE_FAILED;
		}
		
		return false;
	}

	if (should_report(target)) {
		pint_target(target->name, true);
		note_start_order(target);
	}

	if (target->kind != TARGKIND_SERVICE) {
		target->state = TARGSTATE_DONE;
		satisfy_dependents(target);
	}
	
	return true;
}

bool graph_start_target(const char* name) {
	if (!name) {
		return false;
	}
	
	target_t* target = targetreg_find(name);
	if (!target) {
		return false;
	}
	
	if (strcmp(name, "default") == 0) {
		return false;
	}
	
	if (target->state == TARGSTATE_RUNNING || target->state == TARGSTATE_DONE) {
		return true;
	}

	if (target->state == TARGSTATE_FAILED || target->state == TARGSTATE_SHUTDOWN || target->state == TARGSTATE_TERMINATED) {
		target->state = TARGSTATE_IDLE;
		target->pid = 0;
		target->restart_delay_cs = 0;
		target->restart_failures = 0;
		target->next_restart_tick = 0;
	}

	bool ok = start_one(target);
	if (!ok && target->state != TARGSTATE_RUNNING) {
		if (target->kind != TARGKIND_SERVICE) {
			target->state = TARGSTATE_FAILED;
		}
	}
	
	return ok;
}

static bool stop_one(target_t* target) {
	if (!target) {
		return false;
	}

	for (size_t i = 0; i < target->dependent_count; i++) {
		target_t* dep = targetreg_find(target->dependents[i]);
		if (!dep) {
			continue;
		}
		
		if (dep->state == TARGSTATE_RUNNING || (dep->kind == TARGKIND_MOUNT && dep->state == TARGSTATE_DONE)) {
			(void)stop_one(dep);
		}
	}

	if (target->state != TARGSTATE_RUNNING && !(target->kind == TARGKIND_MOUNT && target->state == TARGSTATE_DONE)) {
		return true;
	}

	bool ok = true;
	if (target->kind == TARGKIND_SERVICE) {
		ok = service_stop(target);
	} else {
		ok = shutdownt_auto(target);
		if (!ok) {
			target->state = TARGSTATE_FAILED;
		} else {
			target->state = TARGSTATE_SHUTDOWN;
		}
	}

	if (should_report(target)) {
		pint_shutdown_target(target->name, ok);
	}
	
	return ok;
}

bool graph_stop_target(const char* name) {
	if (!name) {
		return false;
	}
	
	target_t* target = targetreg_find(name);
	if (!target) {
		return false;
	}
	
	if (strcmp(name, "default") == 0) {
		return false;
	}
	
	return stop_one(target);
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
