/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "targetl.h"
#include "pint.h"
#include "targetreg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runners.h"
#include <panuti/dirent.h>
#include <panuti/handle.h>
#include <panuti/stat.h>

#define PINT_TARGETDIR "/dkr/pda/pint/targets"
#define PINT_TARGETEXT ".target"
#define PINT_TARGETSUFFIX_LEN 7
#define PINT_TARGETLINE_MAX 1024
#define PINT_TARGETFILE_MAX 65536
#define PINT_TARGETPATH_MAX 512

typedef struct target_flags {
	bool kind;
	bool exec;
	bool restart;
	bool device;
	bool fstype;
	bool where;
} target_flags_t;

static char* trim_line(char* s) {
	while (*s == ' ' || *s == '\t' || *s == '\r') {
		s++;
	}

	char* end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) {
		end--;
	}

	*end = '\0';
	return s;
}

static bool append_string(char*** list, size_t* count, const char* str) {
	char** nl = realloc(*list, (*count + 2) * sizeof(**list));
	if (!nl) {
		return false;
	}

	char* copy = strdup(str);
	if (!copy) {
		*list = nl;
		(*list)[*count] = NULL;
		return false;
	}

	*list = nl;
	(*list)[*count] = copy;
	(*list)[*count + 1] = NULL;
	(*count)++;
	return true;
}

static bool append_words(char*** list, size_t* count, char* value) {
	char* save = NULL;

	for (char* word = strtok_r(value, " \t\r\n", &save); word;
		word = strtok_r(NULL, " \t\r\n", &save)) {
		if (!append_string(list, count, word)) {
			return false;
		}
	}

	return true;
}

static bool set_owned_string(char** dst, char* value) {
	if (*value == '\0') {
		return false;
	}

	char* copy = strdup(value);
	if (!copy) {
		return false;
	}

	free(*dst);
	*dst = copy;
	return true;
}

static bool parse_kind(const char* value, target_kind_t* kind) {
	if (strcmp(value, "group") == 0) {
		*kind = TARGKIND_GROUP;
	} else if (strcmp(value, "service") == 0) {
		*kind = TARGKIND_SERVICE;
	} else if (strcmp(value, "oneshot") == 0) {
		*kind = TARGKIND_ONESHOT;
	} else if (strcmp(value, "mount") == 0) {
		*kind = TARGKIND_MOUNT;
	} else {
		return false;
	}

	return true;
}

static bool parse_restart(const char* value, srestart_type_t* restart) {
	if (strcmp(value, "no") == 0) {
		*restart = SRESTART_NEVER;
	} else if (strcmp(value, "on-failure") == 0) {
		*restart = SRESTART_ONFAIL;
	} else if (strcmp(value, "always") == 0) {
		*restart = SRESTART_ALWAYS;
	} else {
		return false;
	}

	return true;
}

static bool parse_line(char* line, target_t* out, target_flags_t* flags) {
	char* eq = strchr(line, '=');
	if (!eq) {
		return false;
	}

	*eq = '\0';
	char* key = trim_line(line);
	char* value = trim_line(eq + 1);

	if (*key == '\0') {
		return false;
	}

	if (strcmp(key, "kind") == 0) {
		if (flags->kind || !parse_kind(value, &out->kind)) {
			return false;
		}

		flags->kind = true;
		return true;
	}

	if (strcmp(key, "requires") == 0) {
		return append_words(&out->requires, &out->require_count, value);
	}

	if (strcmp(key, "wants") == 0) {
		return append_words(&out->wants, &out->want_count, value);
	}

	if (strcmp(key, "exec") == 0) {
		if (flags->exec || !set_owned_string(&out->exec, value)) {
			return false;
		}

		flags->exec = true;
		return true;
	}

	if (strcmp(key, "args") == 0) {
		return append_words(&out->argv, &out->argc, value);
	}

	if (strcmp(key, "restart") == 0) {
		if (flags->restart || !parse_restart(value, &out->srestart_type)) {
			return false;
		}

		flags->restart = true;
		return true;
	}

	if (strcmp(key, "device") == 0) {
		if (flags->device || !set_owned_string(&out->dev, value)) {
			return false;
		}

		flags->device = true;
		return true;
	}

	if (strcmp(key, "fstype") == 0) {
		if (flags->fstype || !set_owned_string(&out->fstype, value)) {
			return false;
		}

		flags->fstype = true;
		return true;
	}

	if (strcmp(key, "where") == 0) {
		if (flags->where || !set_owned_string(&out->where, value)) {
			return false;
		}

		flags->where = true;
		return true;
	}

	return false;
}

static bool parse_targetf(const char* fc, target_t* out) {
	target_flags_t flags = {0};
	char line[PINT_TARGETLINE_MAX];
	const char* p = fc;

	if (!fc || !out) {
		return false;
	}

	memset(out, 0, sizeof(*out));
	out->state = TARGSTATE_IDLE;
	out->srestart_type = SRESTART_NONE;

	while (*p != '\0') {
		const char* e = strchr(p, '\n');
		size_t len = e ? (size_t)(e - p) : strlen(p);
		if (len >= sizeof(line)) {
			return false;
		}

		memcpy(line, p, len);
		line[len] = '\0';

		char* t = trim_line(line);
		if (*t != '\0' && *t != '#') {
			if (!parse_line(t, out, &flags)) {
				return false;
			}
		}

		p = e ? e + 1 : p + len;
	}

	if (!flags.kind) {
		return false;
	}

	if (out->kind == TARGKIND_SERVICE || out->kind == TARGKIND_ONESHOT) {
		if (!flags.exec) {
			return false;
		}

		if (out->kind == TARGKIND_SERVICE && !flags.restart) {
			out->srestart_type = SRESTART_NEVER;
		}
	} else if (flags.exec || out->argc > 0) {
		return false;
	}

	if (out->kind == TARGKIND_MOUNT) {
		if (!flags.device || !flags.fstype || !flags.where) {
			return false;
		}
	} else if (flags.device || flags.fstype || flags.where) {
		return false;
	}

	if (out->kind != TARGKIND_SERVICE && flags.restart) {
		return false;
	}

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

static void free_target(target_t* t) {
	if (!t) {
		return;
	}

	free(t->name);
	free_string_list(t->requires);
	free_string_list(t->wants);
	free_string_list(t->argv);
	free_string_list(t->dependents);
	free(t->exec);
	free(t->dev);
	free(t->fstype);
	free(t->where);
	free(t);
}

static void free_target_contents(target_t* t) {
	if (!t) {
		return;
	}

	free_string_list(t->requires);
	free_string_list(t->wants);
	free_string_list(t->argv);
	free_string_list(t->dependents);
	free(t->exec);
	free(t->dev);
	free(t->fstype);
	free(t->where);
	t->requires = NULL;
	t->require_count = 0;
	t->wants = NULL;
	t->want_count = 0;
	t->argv = NULL;
	t->argc = 0;
	t->dependents = NULL;
	t->dependent_count = 0;
	t->exec = NULL;
	t->dev = NULL;
	t->fstype = NULL;
	t->where = NULL;
}

static bool copy_string_list(char*** dst, size_t* dst_count, char** src, size_t src_count) {
	*dst = NULL;
	*dst_count = 0;
	for (size_t i = 0; i < src_count; i++) {
		if (!append_string(dst, dst_count, src[i])) {
			free_string_list(*dst);
			*dst = NULL;
			*dst_count = 0;
			return false;
		}
	}
	
	return true;
}

static bool update_target(target_t* dst, target_t* src) {
	free_target_contents(dst);
	dst->kind = src->kind;
	dst->srestart_type = src->srestart_type;

	if (!copy_string_list(&dst->requires, &dst->require_count, src->requires, src->require_count)) {
		return false;
	} else if (!copy_string_list(&dst->wants, &dst->want_count, src->wants, src->want_count)) {
		return false;
	} else if (!copy_string_list(&dst->argv, &dst->argc, src->argv, src->argc)) {
		return false;
	}

	if (src->exec) {
		dst->exec = strdup(src->exec);
		if (!dst->exec) {
			return false;
		}
	}
	
	if (src->dev) {
		dst->dev = strdup(src->dev);
		if (!dst->dev) {
			return false;
		}
	}
	
	if (src->fstype) {
		dst->fstype = strdup(src->fstype);
		if (!dst->fstype) {
			return false;
		}
	}
	
	if (src->where) {
		dst->where = strdup(src->where);
		if (!dst->where) {
			return false;
		}
	}
	
	return true;
}

static bool load_target_file(const char* path, const char* name) {
	dirent_entry_t st;
	if (stat(path, &st) != 0 || st.type == INODE_DIR) {
		pint_printf("pint: cannot stat target file: %s\n", path);
		return false;
	}
	
	if (st.size == (size_t)-1 || st.size > PINT_TARGETFILE_MAX) {
		pint_printf("pint: target file invalid or too large: %s\n", path);
		return false;
	}

	char* data = malloc(st.size + 1);
	if (!data) {
		pint_printf("pint: out of memory loading target: %s\n", path);
		return false;
	}

	FILE* file = fopen(path, "r");
	if (!file) {
		pint_printf("pint: cannot open target file: %s\n", path);
		free(data);
		return false;
	}

	size_t b = 0;
	while (b < st.size) {
		size_t n = fread(data + b, 1, st.size - b, file);
		if (n == 0) {
			break;
		}
		
		b += n;
	}

	int read_failed = ferror(file);
	fclose(file);

	if (read_failed || b < st.size) {
		pint_printf("pint: cannot read target file: %s\n", path);
		free(data);
		return false;
	}

	data[b] = '\0';

	target_t* t = calloc(1, sizeof(*t));
	if (!t) {
		pint_printf("pint: out of memory loading target: %s\n", path);
		free(data);
		return false;
	}

	if (!parse_targetf(data, t)) {
		pint_printf("pint: invalid target file: %s\n", path);
		free_target(t);
		free(data);
		return false;
	}

	t->name = strdup(name);
	free(data);
	if (!t->name) {
		pint_printf("pint: out of memory loading target: %s\n", path);
		free_target(t);
		return false;
	}

	target_t* existing = targetreg_find(name);
	if (existing) {
		bool ok = update_target(existing, t);
		free_target(t);
		if (!ok) {
			pint_printf("pint: out of memory updating target: %s\n", name);
			return false;
		}
		
		return true;
	}

	if (!targetreg_insert(t)) {
		pint_printf("pint: duplicate or invalid target name: %s\n", t->name);
		free_target(t);
		return false;
	}

	return true;
}

bool load_targets(void) {
	int dirfd = handle_open(PINT_TARGETDIR);
	if (dirfd < 0) {
		pint_printf("pint: cannot open target dir %s\n", PINT_TARGETDIR);
		return false;
	}

	bool ok = true;
	dirent_entry_t entry;
	while (readdir(dirfd, &entry) == 0) {
		size_t namelen = strlen(entry.name);
		if (namelen <= PINT_TARGETSUFFIX_LEN ||
			strcmp(entry.name + namelen - PINT_TARGETSUFFIX_LEN, PINT_TARGETEXT) != 0) {
			continue;
		}

		char path[PINT_TARGETPATH_MAX];
		size_t dirlen = strlen(PINT_TARGETDIR);
		if (dirlen + 1 + namelen + 1 > sizeof(path)) {
			pint_printf("pint: target path too long: %s\n", entry.name);
			ok = false;
			continue;
		}

		memcpy(path, PINT_TARGETDIR, dirlen);
		path[dirlen] = '/';
		memcpy(path + dirlen + 1, entry.name, namelen + 1);

		char name[PINT_TARGETPATH_MAX];
		size_t baselen = namelen - PINT_TARGETSUFFIX_LEN;
		memcpy(name, entry.name, baselen);
		name[baselen] = '\0';

		if (!load_target_file(path, name)) {
			ok = false;
		}
	}

	handle_close(dirfd);
	return ok;
}

