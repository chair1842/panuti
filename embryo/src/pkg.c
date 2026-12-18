/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pkg.h"
#include "tar.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_blank(const char* s) {
	while (*s) {
		if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
			return false;
		}

		s++;
	}

	return true;
}

static void rstrip(char* s) {
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
		s[n - 1] = '\0';
		n--;
	}
}

static char* lskip(char* s) {
	while (*s == ' ' || *s == '\t') {
		s++;
	}

	return s;
}

static bool split_ws2(const char* s, char* a, size_t asz, char* b, size_t bsz) {
	size_t i = 0;
	size_t n = 0;

	while (s[i] == ' ' || s[i] == '\t') {
		i++;
	}

	while (s[i] && s[i] != ' ' && s[i] != '\t') {
		if (n + 1 >= asz) {
			return false;
		}

		a[n++] = s[i++];
	}
	
	a[n] = '\0';

	while (s[i] == ' ' || s[i] == '\t') {
		i++;
	}

	n = 0;
	while (s[i] && s[i] != ' ' && s[i] != '\t') {
		if (n + 1 >= bsz) {
			return false;
		}

		b[n++] = s[i++];
	}
	
	b[n] = '\0';

	while (s[i] == ' ' || s[i] == '\t') {
		i++;
	}

	return !(a[0] == '\0' || b[0] == '\0' || s[i] != '\0');
}

static bool split_ws1(const char* s, char* a, size_t asz) {
	size_t i = 0;
	size_t n = 0;

	while (s[i] == ' ' || s[i] == '\t') {
		i++;
	}

	while (s[i] && s[i] != ' ' && s[i] != '\t') {
		if (n + 1 >= asz) {
			return false;
		}

		a[n++] = s[i++];
	}
	
	a[n] = '\0';

	while (s[i] == ' ' || s[i] == '\t') {
		i++;
	}

	return !(a[0] == '\0' || s[i] != '\0');
}

static bool is_abs_safe(const char* path) {
	const char* p = path;

	if (path[0] != '/') {
		return false;
	}

	while (*p) {
		const char* seg = p;
		size_t seglen = 0;

		while (p[seglen] && p[seglen] != '/') {
			if (p[seglen] == ' ' || p[seglen] == '\t' || p[seglen] == '\r' || p[seglen] == '\n') {
				return false;
			}

			seglen++;
		}

		if (seglen == 2 && seg[0] == '.' && seg[1] == '.') {
			return false;
		}

		p += seglen;
		if (*p == '/') {
			while (*p == '/') {
				p++;
			}
		}
	}

	return true;
}

static const char* normalize_rel(const char* path) {
	while (path[0] == '.' && path[1] == '/') {
		path += 2;
	}

	return path;
}

static bool is_rel_safe(const char* path) {
	const char* p = path;

	if (path[0] == '\0' || path[0] == '/') {
		return false;
	}

	while (*p) {
		const char* seg = p;
		size_t seglen = 0;

		while (p[seglen] && p[seglen] != '/') {
			if (p[seglen] == ' ' || p[seglen] == '\t' || p[seglen] == '\r' || p[seglen] == '\n') {
				return false;
			}

			seglen++;
		}

		if (seglen == 0) {
			return false;
		}

		if (seglen == 1 && seg[0] == '.') {
			return false;
		}

		if (seglen == 2 && seg[0] == '.' && seg[1] == '.') {
			return false;
		}

		p += seglen;
		if (*p == '/') {
			p++;
			if (*p == '\0') {
				return false;
			}
		}
	}

	return true;
}

bool embr_pkg_parse(const char* data, size_t len, embr_pkg_script_t* out, const char* pkgpath) {
	size_t i = 0;
	unsigned long line_no = 0;

	memset(out, 0, sizeof(*out));

	while (i < len) {
		size_t start = i;
		size_t end = i;
		char line[EMBR_PKG_LINE_MAX];
		char* s;
		size_t n;

		while (end < len && data[end] != '\n') {
			end++;
		}

		n = end - start;
		line_no++;

		if (n > 0 && data[start + n - 1] == '\r') {
			n--;
		}

		if (n >= sizeof(line)) {
			printf("embr: %s: .embrpkg.pkg line %lu is too long\n", pkgpath, line_no);
			return false;
		}

		memcpy(line, data + start, n);
		line[n] = '\0';
		i = (end < len) ? end + 1 : end;

		s = lskip(line);
		rstrip(s);

		if (*s == '\0' || is_blank(s) || *s == '#') {
			continue;
		}

		if (out->count >= EMBR_PKG_MAX_LINES) {
			printf("embr: %s: .embrpkg.pkg has too many commands\n", pkgpath);
			return false;
		}

		{
			embr_pkg_cmd_t* cmd = &out->cmds[out->count];

			memset(cmd, 0, sizeof(*cmd));

			if (strncmp(s, "run ", 4) == 0 || strcmp(s, "run") == 0) {
				const char* rest = s + 3;

				while (*rest == ' ' || *rest == '\t') {
					rest++;
				}

				if (*rest == '\0') {
					printf("embr: %s: .embrpkg.pkg line %lu: run needs a command\n", pkgpath, line_no);
					return false;
				}

				cmd->kind = EMBR_PKG_CMD_RUN;
				strncpy(cmd->arg1, rest, sizeof(cmd->arg1) - 1);
				out->count++;
				continue;
			}

			if (strncmp(s, "mkdir ", 6) == 0) {
				cmd->kind = EMBR_PKG_CMD_MKDIR;
				if (!split_ws1(s + 6, cmd->arg1, sizeof(cmd->arg1))) {
					printf("embr: %s: .embrpkg.pkg line %lu: bad mkdir syntax\n", pkgpath, line_no);
					return false;
				}

				if (!is_abs_safe(cmd->arg1)) {
					printf("embr: %s: .embrpkg.pkg line %lu: mkdir path must be absolute and safe\n", pkgpath, line_no);
					return false;
				}

				out->count++;
				continue;
			}

			if (strncmp(s, "file ", 5) == 0) {
				const char* src;

				cmd->kind = EMBR_PKG_CMD_FILE;
				if (!split_ws2(s + 5, cmd->arg1, sizeof(cmd->arg1), cmd->arg2, sizeof(cmd->arg2))) {
					printf("embr: %s: .embrpkg.pkg line %lu: bad file syntax\n", pkgpath, line_no);
					return false;
				}

				src = normalize_rel(cmd->arg1);
				if (src != cmd->arg1) {
					memmove(cmd->arg1, src, strlen(src) + 1);
				}

				if (!is_rel_safe(cmd->arg1)) {
					printf("embr: %s: .embrpkg.pkg line %lu: file source must be a safe relative path\n", pkgpath, line_no);
					return false;
				}

				if (!is_abs_safe(cmd->arg2)) {
					printf("embr: %s: .embrpkg.pkg line %lu: file destination must be absolute and safe\n", pkgpath, line_no);
					return false;
				}

				out->count++;
				continue;
			}

			printf("embr: %s: .embrpkg.pkg line %lu: unknown command\n", pkgpath, line_no);
			return false;
		}
	}

	return embr_pkg_validate(out, pkgpath);
}

bool embr_pkg_validate(const embr_pkg_script_t* script, const char* pkgpath) {
	size_t i = 0;
	size_t file_count = 0;
	bool saw_file = false;
	int phase = 0;

	for (i = 0; i < script->count; i++) {
		const embr_pkg_cmd_t* cmd = &script->cmds[i];

		if (cmd->kind == EMBR_PKG_CMD_RUN) {
			if (phase == 1) {
				phase = 2;
			}
			
			continue;
		}

		if (cmd->kind == EMBR_PKG_CMD_MKDIR) {
			if (phase == 2) {
				printf("embr: %s: .embrpkg.pkg: mkdir appears after post run command\n", pkgpath);
				return false;
			}

			phase = 1;
			continue;
		}

		if (cmd->kind == EMBR_PKG_CMD_FILE) {
			size_t j;

			if (phase == 2) {
				printf("embr: %s: .embrpkg.pkg: file command appears after post run command\n", pkgpath);
				return false;
			}

			for (j = 0; j < i; j++) {
				if (script->cmds[j].kind == EMBR_PKG_CMD_FILE && strcmp(script->cmds[j].arg2, cmd->arg2) == 0) {
					printf("embr: %s: .embrpkg.pkg: duplicate destination '%s'\n", pkgpath, cmd->arg2);
					return false;
				}
			}

			saw_file = true;
			phase = 1;
			file_count++;
			if (file_count > EMBR_PKG_MAX_FILES) {
				printf("embr: %s: .embrpkg.pkg has too many file commands\n", pkgpath);
				return false;
			}
		}
	}

	if (!saw_file) {
		printf("embr: %s: .embrpkg.pkg must contain at least one file command\n", pkgpath);
		return false;
	}

	return true;
}

bool embr_pkg_read(const char* pkgpath, embr_pkg_script_t* out) {
	char* pkg_buf = NULL;
	size_t pkg_size = 0;
	bool ok;

	if (!embr_ustar_read_file(pkgpath, ".embrpkg.pkg", &pkg_buf, &pkg_size)) {
		printf("embr: %s: could not read .embrpkg.pkg\n", pkgpath);
		return false;
	}

	ok = embr_pkg_parse(pkg_buf, pkg_size, out, pkgpath);
	free(pkg_buf);
	return ok;
}

typedef struct pkg_check_ctx {
	const embr_pkg_script_t* script;
	bool* seen;
	size_t seen_count;
} pkg_check_ctx_t;

static bool pkg_walk_cb(const embr_tar_entry_t* entry, void* ctx, const char* pkgpath) {
	pkg_check_ctx_t* c = (pkg_check_ctx_t*)ctx;
	const char* name = embr_tar_normalize_name(entry->name);
	size_t i;

	(void)pkgpath;

	if (name[0] == '\0' || strcmp(name, ".") == 0) {
		return true;
	}

	if (strcmp(name, ".embrpkg.info") == 0 || strcmp(name, ".embrpkg.pkg") == 0) {
		return true;
	}

	if (entry->typeflag == '5') {
		return true;
	}

	for (i = 0; i < c->script->count; i++) {
		if (c->script->cmds[i].kind == EMBR_PKG_CMD_FILE && strcmp(c->script->cmds[i].arg1, name) == 0) {
			c->seen[i] = true;
			return true;
		}
	}

	printf("embr: warning: archive file '%s' is not referenced by .embrpkg.pkg\n", name);
	return true;
}

bool embr_pkg_check_archive(const char* pkgpath, const embr_pkg_script_t* script) {
	pkg_check_ctx_t ctx;
	bool ok = true;
	size_t i;

	memset(&ctx, 0, sizeof(ctx));
	ctx.script = script;
	ctx.seen_count = script ? script->count : 0;
	ctx.seen = (bool*)calloc(ctx.seen_count ? ctx.seen_count : 1, sizeof(bool));
	if (!ctx.seen) {
		printf("embr: out of memory\n");
		return false;
	}

	if (!embr_ustar_walk(pkgpath, pkg_walk_cb, &ctx)) {
		free(ctx.seen);
		return false;
	}

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_FILE && !ctx.seen[i]) {
			printf("embr: %s: .embrpkg.pkg references missing archive file '%s'\n", pkgpath, script->cmds[i].arg1);
			ok = false;
			break;
		}
	}

	free(ctx.seen);
	return ok;
}
