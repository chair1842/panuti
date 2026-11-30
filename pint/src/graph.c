/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "graph.h"
#include "pint.h"
#include "runners.h"
#include "targetreg.h"
#include <stdlib.h>
#include <string.h>

typedef struct graph_build_context {
	bool ok;
} graph_build_context_t;

// if the advantages of dynamic allocation overweigh the simplicity of a static array
// switch to dynamic alloc
// i dont see a use for the complexity
static char* notrudep_targs[32];
static int notrudept_arr_pos = 0;

static bool scanfor_notrudeps(target_t* target) {
	if (target == NULL) {
		return true;
	}

	// already visited
	if (target->visitstate == VISIT_DONE) {
		return true;
	}

	// cycle
	if (target->visitstate == VISIT_ACTIVE) {
		return false;
	}

	target->visitstate = VISIT_ACTIVE;

	if (notrudept_arr_pos >= 32) {
		target->visitstate = VISIT_DONE;
		return false;
	}
	
	if ((target->want_count + target->require_count) == 0) {
		// this is a reference. :)
		notrudep_targs[notrudept_arr_pos++] = target->name;
	}

	for (size_t i = 0;i < target->require_count; i++) {
		if (!scanfor_notrudeps(targetreg_find(target->requires[i]))) {
			return false;
		}
	}
	
	for (size_t i = 0;i < target->want_count; i++) {
		if (!scanfor_notrudeps(targetreg_find(target->wants[i]))) {
			return false;
		}
	}

	target->visitstate = VISIT_DONE;

	return true;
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

static void clear_dependents(target_t* target, void* context) {
	(void)context;
	free_string_list(target->dependents);
	target->dependents = NULL;
	target->dependent_count = 0;
}

static void init_remaining_dependencies(target_t* target, void* context) {
	(void)context;
	target->remaining_dependencies = target->require_count;
}

static bool append_dependent(target_t* dependency, const char* name) {
	for (size_t i = 0; i < dependency->dependent_count; i++) {
		if (strcmp(dependency->dependents[i], name) == 0) {
			return true;
		}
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
		if (dependency && !append_dependent(dependency, target->name)) {
			context->ok = false;
			return;
		}
	}

	for (size_t i = 0; i < target->want_count; i++) {
		target_t* dependency = targetreg_find(target->wants[i]);
		if (dependency && !append_dependent(dependency, target->name)) {
			context->ok = false;
			return;
		}
	}
}

bool graph_init() {
	graph_build_context_t context = { true };

	notrudept_arr_pos = 0;
	targetreg_reset_visitstates();
	targetreg_for_each(clear_dependents, NULL);
	targetreg_for_each(init_remaining_dependencies, NULL);
	targetreg_for_each(build_dependents, &context);

	if (!context.ok) {
		targetreg_for_each(clear_dependents, NULL);
		return false;
	}

	if (!scanfor_notrudeps(targetreg_find("default"))) {
		targetreg_reset_visitstates();
		return false;
	}

	return true;
}

static bool run_target(target_t* target) {
	runtarg_auto(target);
	return true;
}

bool graph_targ_start() {
	targetreg_reset_visitstates();
	return run_target(targetreg_find("default"));
}