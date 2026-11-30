/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "targetreg.h"
#include <stdlib.h>
#include <string.h>

#define TARGETREG_BUCKETS 16

typedef struct targetreg_entry {
	char* key;
	target_t* target;
	struct targetreg_entry* next;
} targetreg_entry_t;

typedef struct target_registry {
	targetreg_entry_t** buckets;
	size_t count;
	size_t cap;
} target_registry_t;

static target_registry_t reg;

// this is the djb2 hasing algo. they say its really fast. idk just copied from the internet
static size_t hash_str(const char* str) {
	size_t hash = 5381;

	while (*str) {
		hash = ((hash << 5) + hash) + (unsigned char)*str;
		str++;
	}

	return hash;
}

bool targetreg_init() {
	reg.buckets = calloc(TARGETREG_BUCKETS, sizeof(targetreg_entry_t*));

	if (!reg.buckets) {
		return false;
	}

	reg.cap = TARGETREG_BUCKETS;
	reg.count = 0;

	return true;
}

bool targetreg_insert(target_t *target) {
	if (!reg.buckets || !target || !target->name) {
		return false;
	}

	size_t index = hash_str(target->name) % reg.cap;

	targetreg_entry_t* cur = reg.buckets[index];
	while (cur != NULL) {
		if (strcmp(cur->key, target->name) == 0) {
			return false;
		}

		cur = cur->next;
	}

	targetreg_entry_t* entry = malloc(sizeof(targetreg_entry_t));
	if (!entry) {
		return false;
	}

	entry->key = malloc(strlen(target->name) + 1);
	if (!entry->key) {
		free(entry);
		return false;
	}

	strcpy(entry->key, target->name);

	entry->target = target;
	entry->next = reg.buckets[index];
	reg.buckets[index] = entry;
	reg.count++;

	return true;
}

target_t* targetreg_find(const char* name) {
	if (!reg.buckets || !name || reg.cap == 0) {
		return NULL;
	}

	size_t index = hash_str(name) % reg.cap;

	targetreg_entry_t* cur = reg.buckets[index];
	while (cur != NULL) {
		if (strcmp(cur->key, name) == 0) {
			return cur->target;
		}

		cur = cur->next;
	}

	return NULL;
}

void targetreg_for_each(void (*callback)(target_t*, void*), void* context) {
	if (!reg.buckets || !callback) {
		return;
	}

	for (size_t i = 0; i < reg.cap; i++) {
		targetreg_entry_t* current = reg.buckets[i];
		while (current != NULL) {
			callback(current->target, context);
			current = current->next;
		}
	}
}

void targetreg_reset_visitstates() {
    if (!reg.buckets) {
        return;
    }
	
    for (size_t i = 0; i < reg.cap; i++) {
        targetreg_entry_t* current = reg.buckets[i];
        while (current != NULL) {
            current->target->visitstate = VISIT_UNSEEN;
            current = current->next;
        }
    }
}