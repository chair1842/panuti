/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "install.h"
#include "info.h"
#include "instdb.h"
#include "pkg.h"
#include "tar.h"
#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/stat.h>
#include <panuti/syscall/syscallsf.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* install_kind_name(embr_install_kind_t kind) {
	switch (kind) {
		case EMBR_INSTALL_FRESH:
			return "fresh install";
		case EMBR_INSTALL_UPGRADE:
			return "upgrade";
		case EMBR_INSTALL_REINSTALL:
			return "reinstall";
		case EMBR_INSTALL_DOWNGRADE:
			return "downgrade";
		default:
			return "install";
	}
}

static bool is_printable(unsigned char c) {
	return c >= 32 && c <= 126;
}

static void print_escaped(const char* s) {
	for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
		if (*p == '\\') {
			printf("\\\\");
		} else if (*p == '\n') {
			printf("\\n");
		} else if (*p == '\r') {
			printf("\\r");
		} else if (*p == '\t') {
			printf("\\t");
		} else if (is_printable(*p)) {
			putchar(*p);
		} else {
			printf("\\x%02x", (unsigned int)*p);
		}
	}
}

static bool remove_file_if_exists(const char* path);

static bool confirm_run_commands(const embr_pkg_script_t* script) {
	size_t i;
	bool saw_file = false;
	size_t pre = 0;
	size_t post = 0;

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
			if (saw_file) {
				post++;
			} else {
				pre++;
			}
		} else if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
			saw_file = true;
		}
	}

	if (pre == 0 && post == 0) {
		return true;
	}

	printf("\nthis package contains run commands:\n");

	if (pre > 0) {
		printf("  pre-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			if (!saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}

	if (post > 0) {
		printf("  post-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			if (saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}

	printf("allow these commands to run? [y/N]: ");

	{
		char buf[16];
		int n = handle_read(0, buf, sizeof(buf) - 1);
		int first = (n > 0) ? (unsigned char)buf[0] : 'n';

		while (n > 0) {
			bool has_nl = false;
			int j;

			for (j = 0; j < n; j++) {
				if (buf[j] == '\n') {
					has_nl = true;
					break;
				}
			}

			if (has_nl) {
				break;
			}

			n = handle_read(0, buf, sizeof(buf) - 1);
		}

		if (first != 'y' && first != 'Y') {
			printf("embr: install aborted\n");
			return false;
		}
	}

	return true;
}

static bool ensure_dir_exists(const char* path) {
	dirent_entry_t ent;

	if (stat(path, &ent) == 0) {
		if (ent.type == INODE_DIR) {
			return true;
		}

		printf("embr: '%s' exists but is not a directory\n", path);
		return false;
	}

	if (mkdir(path) == 0) {
		return true;
	}

	if (stat(path, &ent) == 0 && ent.type == INODE_DIR) {
		return true;
	}

	printf("embr: failed to create directory '%s'\n", path);
	return false;
}

static bool mkdir_p(const char* path, char (*created_dirs)[EMBR_PKG_LINE_MAX], size_t* ndirs) {
	char tmp[EMBR_PKG_LINE_MAX];
	size_t len;
	size_t i;
	dirent_entry_t ent;

	if (!path || path[0] == '\0') {
		printf("embr: invalid empty directory path\n");
		return false;
	}

	len = strlen(path);
	if (len >= sizeof(tmp)) {
		printf("embr: directory path is too long: '%s'\n", path);
		return false;
	}

	strcpy(tmp, path);
	while (len > 1 && tmp[len - 1] == '/') {
		tmp[len - 1] = '\0';
		len--;
	}

	if (stat(tmp, &ent) == 0) {
		return ent.type == INODE_DIR;
	}

	for (i = 1; tmp[i]; i++) {
		if (tmp[i] == '/') {
			char c = tmp[i];
			tmp[i] = '\0';
			if (stat(tmp, &ent) != 0) {
				if (mkdir(tmp) != 0) {
					if (stat(tmp, &ent) != 0 || ent.type != INODE_DIR) {
						printf("embr: failed to create directory '%s'\n", tmp);
						tmp[i] = c;
						return false;
					}
				} else if (created_dirs && ndirs && *ndirs < EMBR_PKG_MAX_LINES) {
					strcpy(created_dirs[*ndirs], tmp);
					(*ndirs)++;
				}
			} else if (ent.type != INODE_DIR) {
				printf("embr: '%s' exists but is not a directory\n", tmp);
				tmp[i] = c;
				return false;
			}
			
			tmp[i] = c;
		}
	}

	if (stat(tmp, &ent) == 0) {
		if (ent.type == INODE_DIR) {
			return true;
		}

		printf("embr: '%s' exists but is not a directory\n", tmp);
		return false;
	}

	if (mkdir(tmp) != 0) {
		if (stat(tmp, &ent) != 0 || ent.type != INODE_DIR) {
			printf("embr: failed to create directory '%s'\n", tmp);
			return false;
		}
		
		return true;
	}

	if (created_dirs && ndirs && *ndirs < EMBR_PKG_MAX_LINES) {
		strcpy(created_dirs[*ndirs], tmp);
		(*ndirs)++;
	}

	return true;
}

static bool ensure_parent_dirs(const char* path) {
	char tmp[512];
	size_t len;
	size_t i;

	len = strlen(path);
	if (len == 0 || len >= sizeof(tmp)) {
		printf("embr: invalid or too-long path for parent directory creation: '%s'\n", path ? path : "(null)");
		return false;
	}

	strcpy(tmp, path);
	for (i = 1; tmp[i]; i++) {
		if (tmp[i] == '/') {
			char c = tmp[i];
			tmp[i] = '\0';
			if (!ensure_dir_exists(tmp)) {
				tmp[i] = c;
				return false;
			}
			tmp[i] = c;
		}
	}

	return true;
}

static bool write_all_fd(int fd, const void* data, size_t len) {
	const unsigned char* p = (const unsigned char*)data;
	size_t off = 0;

	while (off < len) {
		int n = handle_write(fd, p + off, len - off);
		if (n < 0) {
			printf("embr: write failed (error %d)\n", n);
			return false;
		}

		if (n == 0) {
			printf("embr: write failed (unexpected EOF)\n");
			return false;
		}
		
		off += (size_t)n;
	}

	return true;
}

static bool remove_file_if_exists(const char* path) {
	dirent_entry_t ent;

	if (stat(path, &ent) != 0) {
		return true;
	}

	if (panutisysf_unlink(path) == 0) {
		return true;
	}

	if (stat(path, &ent) != 0) {
		return true;
	}

	printf("embr: failed to remove file '%s'\n", path);
	return false;
}

static bool make_backup_path(const char* dest, char* out, size_t outsz) {
	static const char suffix[] = ".embrbak";
	size_t dlen = strlen(dest);
	if (dlen + sizeof(suffix) > outsz) {
		printf("embr: backup path is too long for '%s'\n", dest);
		return false;
	}
	
	memcpy(out, dest, dlen);
	memcpy(out + dlen, suffix, sizeof(suffix));
	return true;
}

static void rollback_backups(
	const char (*backup_paths)[EMBR_PKG_LINE_MAX],
	const char (*dest_paths)[EMBR_PKG_LINE_MAX],
	size_t n
) {
	size_t i;
	for (i = n; i > 0; i--) {
		panutisysf_unlink(dest_paths[i - 1]);
		panutisysf_rename(backup_paths[i - 1], dest_paths[i - 1]);
	}
}

static void cleanup_backups(const char (*backup_paths)[EMBR_PKG_LINE_MAX], size_t n) {
	size_t i;
	for (i = 0; i < n; i++) {
		remove_file_if_exists(backup_paths[i]);
	}
}

static bool run_pur_c(const char* cmd, int* exit_code_out) {
	char* argv[4];
	pid_t pid;
	int ec = -1;
	int rc;

	argv[0] = "pur";
	argv[1] = "-c";
	argv[2] = (char*)cmd;
	argv[3] = NULL;

	pid = procreate("/dkr/usr/bin/pur", argv, 3, NULL, 0, NULL, 0);
	if ((int32_t)pid < 0) {
		printf("embr: failed to start pur for command\n");
		return false;
	}

	rc = wait(pid, &ec);
	if (rc != 0) {
		printf("embr: failed waiting for command\n");
		return false;
	}

	*exit_code_out = ec;
	return true;
}

static void rollback_created(
	const char (*created_files)[EMBR_PKG_LINE_MAX], size_t nfiles,
    const char (*created_dirs)[EMBR_PKG_LINE_MAX], size_t ndirs
) {
	size_t i;
	for (i = nfiles; i > 0; i--) {
		remove_file_if_exists(created_files[i - 1]);
	}

	for (i = ndirs; i > 0; i--) {
		panutisysf_unlink(created_dirs[i - 1]);
	}
}

static bool script_has_files(const embr_pkg_script_t* script, const char* dest) {
	size_t i;
	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_FILE && strcmp(script->cmds[i].arg2, dest) == 0) {
			return true;
		}
	}
	
	return false;
}

static bool join_root_path(const char* root, const char* dest, char* out, size_t outsz) {
	size_t rlen = strlen(root);
	size_t dlen = strlen(dest);
	size_t need;
	size_t off = 0;

	if (!root || !dest || dest[0] != '/') {
		printf("embr: invalid root/destination path (root='%s', dest='%s')\n",
			root ? root : "(null)", dest ? dest : "(null)");
		return false;
	}

	while (rlen > 1 && root[rlen - 1] == '/') {
		rlen--;
	}

	if (rlen == 1 && root[0] == '/') {
		need = dlen + 1;
		if (need > outsz) {
			printf("embr: target path is too long for '%s'\n", dest);
			return false;
		}
		
		memcpy(out, dest, dlen + 1);
		return true;
	}

	need = rlen + dlen + 1;
	if (need > outsz) {
		printf("embr: target path is too long for root '%s' + '%s'\n", root, dest);
		return false;
	}

	memcpy(out, root, rlen);
	off = rlen;
	memcpy(out + off, dest, dlen + 1);
	return true;
}

static bool root_is_writable(const char* root) {
	char probe[512];
	int fd;
	uint64_t zero = 0;
	static const char suffix[] = "/.embr-write-test";

	if (strlen(root) + sizeof(suffix) > sizeof(probe)) {
		printf("embr: root path is too long for write test: '%s'\n", root);
		return false;
	}

	strcpy(probe, root);
	strcat(probe, suffix);

	panutisysf_mkfile(probe);
	fd = handle_open(probe);
	if (fd < 0) {
		printf("embr: root '%s' is not writable (cannot create '%s')\n", root, probe);
		return false;
	}

	if (panutisysf_resize(fd, &zero) != 0) {
		handle_close(fd);
		panutisysf_unlink(probe);
		printf("embr: root '%s' is not writable (resize failed for '%s')\n", root, probe);
		return false;
	}
	handle_close(fd);
	panutisysf_unlink(probe);
	return true;
}

static void print_run_commands(const embr_pkg_script_t* script) {
	size_t i;
	bool saw_file = false;
	size_t pre = 0;
	size_t post = 0;

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
			if (saw_file) {
				post++;
			} else {
				pre++;
			}
		} else if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
			saw_file = true;
		}
	}

	if (pre == 0 && post == 0) {
		return;
	}

	printf("\nrun commands (will NOT be executed with -r; run after first boot):\n");
	if (pre > 0) {
		printf("  pre-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			
			if (!saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}
	
	if (post > 0) {
		printf("  post-install:\n");
		saw_file = false;
		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				saw_file = true; continue;
			}
			
			if (saw_file && script->cmds[i].kind == EMBR_PKG_CMD_RUN) {
				printf("    - ");
				print_escaped(script->cmds[i].arg1);
				printf("\n");
			}
		}
	}
}

static bool has_run_commands(const embr_pkg_script_t* script) {
	size_t i;
	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_RUN) return true;
	}
	
	return false;
}

bool embr_cmd_install(const char* pkgpath, const char* root, bool reinstall, bool downgrade) {
	// uhh what the actual fuck
	embr_pkginfo_t* info = (embr_pkginfo_t*)malloc(sizeof(*info));
	embr_pkg_script_t* script = (embr_pkg_script_t*)malloc(sizeof(*script));
	embr_pkg_script_t* oldscript = (embr_pkg_script_t*)malloc(sizeof(*oldscript));
	embr_pkg_script_t* rooted = (embr_pkg_script_t*)malloc(sizeof(*rooted));
	bool have_oldscript = false;
	embr_install_kind_t kind;
	size_t file_count = 0;
	size_t dir_count = 0;
	size_t i;
	char info_path[512];
	char script_path[512];
	char script_new_path[560];
	char dbdir[512];
	bool record_written = false;
	bool record_is_new = false;
	bool info_written = false;
	bool use_root = false;
	
	char (*created_files)[EMBR_PKG_LINE_MAX] = (char (*)[EMBR_PKG_LINE_MAX])malloc(
		sizeof(*created_files) * EMBR_PKG_MAX_FILES
	);
	
	size_t created_file_count = 0;
	
	char (*created_dirs)[EMBR_PKG_LINE_MAX] = (char (*)[EMBR_PKG_LINE_MAX])malloc(
		sizeof(*created_dirs) * EMBR_PKG_MAX_LINES
	);
	
	size_t created_dir_count = 0;
	
	char (*backup_files)[EMBR_PKG_LINE_MAX] = (char (*)[EMBR_PKG_LINE_MAX])malloc(
		sizeof(*backup_files) * EMBR_PKG_MAX_FILES
	);
	
	char (*backup_dests)[EMBR_PKG_LINE_MAX] = (char (*)[EMBR_PKG_LINE_MAX])malloc(
		sizeof(*backup_dests) * EMBR_PKG_MAX_FILES
	);
	
	size_t backup_count = 0;
	
	bool ok = false;

	if (
		!info ||
		!script ||
		!oldscript ||
		!rooted ||
		!created_files ||
		!created_dirs ||
		!backup_files ||
		!backup_dests
	) {
		printf("embr: out of memory\n");
		goto cleanup;
	}

	if (!root || root[0] == '\0') {
		root = EMBR_DEFAULT_ROOT;
	}
	if (root[0] != '/') {
		printf("embr: root must be an absolute path: '%s'\n", root);
		goto cleanup;
	}

	{
		const char* p = root;
		while (*p) {
			if (p[0] == '/' && p[1] == '.' && p[2] == '.' && (p[3] == '/' || p[3] == '\0')) {
				printf("embr: unsafe root path: '%s'\n", root);
				goto cleanup;
			}
			
			p++;
		}
	}
	
	use_root = (strcmp(root, EMBR_DEFAULT_ROOT) != 0);

	char* pkg_meta = NULL;
	size_t pkg_meta_size = 0;
	char* info_meta = NULL;
	size_t info_meta_size = 0;

	{
		if (!embr_ustar_load_meta(pkgpath, info, &info_meta, &info_meta_size, &pkg_meta, &pkg_meta_size)) {
			goto cleanup;
		}
		
		if (!embr_pkg_parse(pkg_meta, pkg_meta_size, script, pkgpath)) {
			goto cleanup;
		}
	}

	if (!embr_db_dir_for_root(root, dbdir, sizeof(dbdir))) {
		printf("embr: root path is too long\n");
		goto cleanup;
	}

	if (!embr_db_check_state(dbdir, info->name, info->pkgver, reinstall, downgrade, &kind)) {
		goto cleanup;
	}

	{
		dirent_entry_t rent;
		if (stat(root, &rent) != 0) {
			printf("embr: root '%s' does not exist\n", root);
			goto cleanup;
		}
		
		if (rent.type != INODE_DIR) {
			printf("embr: root '%s' is not a directory\n", root);
			goto cleanup;
		}
		
		if (!root_is_writable(root)) {
			printf("embr: root '%s' is not writable\n", root);
			goto cleanup;
		}
	}

	{
		memset(rooted, 0, sizeof(*rooted));
		rooted->count = script->count;
		for (i = 0; i < script->count; i++) {
			rooted->cmds[i] = script->cmds[i];
			if (script->cmds[i].kind == EMBR_PKG_CMD_MKDIR) {
				if (
					!join_root_path(
						root,
						script->cmds[i].arg1,
						rooted->cmds[i].arg1,
						sizeof(rooted->cmds[i].arg1))
				) {
					printf("embr: target path is too long for '%s'\n", script->cmds[i].arg1);
					goto cleanup;
				}
			} else if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
				if (
					!join_root_path(
						root,
						script->cmds[i].arg2,
						rooted->cmds[i].arg2,
						sizeof(rooted->cmds[i].arg2))
				) {
					printf("embr: target path is too long for '%s'\n", script->cmds[i].arg2);
					goto cleanup;
				}
			}
		}
		
		if (!embr_db_check_conflicts(dbdir, info->name, rooted, root)) {
			goto cleanup;
		}
	}

	if (!embr_db_check_deps(dbdir, info->requires)) {
		goto cleanup;
	}

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
			file_count++;
		} else if (script->cmds[i].kind == EMBR_PKG_CMD_MKDIR) {
			dir_count++;
		}
	}

	if (info->version[0] != '\0') {
		printf("\033[97m%s %s (pkgver %s)\033[0m\n", info->name, info->version, info->pkgver_str);
	} else {
		printf("\033[97m%s %s\033[0m\n", info->name, info->pkgver_str);
	}
	
	printf("action: %s\n", install_kind_name(kind));
	printf("root: %s\n", root);
	printf("files: %zu, directories: %zu\n", file_count, dir_count);

	if (use_root) {
		if (has_run_commands(script)) {
			print_run_commands(script);
		}
	} else {
		if (!confirm_run_commands(script)) {
			goto cleanup;
		}
	}

	if (
		!embr_db_pkginfo_path(dbdir, info->name, info_path, sizeof(info_path)) ||
	    !embr_db_pkgscript_path(dbdir, info->name, script_path, sizeof(script_path))
	) {
		printf("embr: package name is too long: '%s'\n", info->name);
		goto cleanup;
	}

	if (strlen(script_path) + 4 >= sizeof(script_new_path)) {
		printf("embr: package name is too long: '%s'\n", info->name);
		goto cleanup;
	}
	
	strcpy(script_new_path, script_path);
	strcat(script_new_path, ".new");

	if (kind != EMBR_INSTALL_FRESH) {
		bool found = false;
		if (embr_db_read_script(dbdir, info->name, oldscript, &found) && found) {
			have_oldscript = true;
		}
	}

	{
		char p[512];
		size_t rlen = strlen(root);
		while (rlen > 1 && root[rlen - 1] == '/') rlen--;
		if (rlen == 1 && root[0] == '/') {
			p[0] = '\0';
		} else {
			memcpy(p, root, rlen);
			p[rlen] = '\0';
		}
		
		{
			char d1[512];
			char d2[512];
			char d3[512];
			if (rlen == 1 && root[0] == '/') {
				strcpy(d1, "/pda");
				strcpy(d2, "/pda/embr");
				strcpy(d3, "/pda/embr/ipkg");
			} else {
				size_t plen = strlen(p);
				if (plen + 5 >= sizeof(d1) || plen + 10 >= sizeof(d2) || plen + 15 >= sizeof(d3)) {
					printf("embr: root path is too long\n");
					goto cleanup;
				}
				
				strcpy(d1, p); strcat(d1, "/pda");
				strcpy(d2, p); strcat(d2, "/pda/embr");
				strcpy(d3, p); strcat(d3, "/pda/embr/ipkg");
			}
			if (!ensure_dir_exists(d1) || !ensure_dir_exists(d2) || !ensure_dir_exists(d3)) {
				printf("embr: failed to create package db directory '%s'\n", dbdir);
				goto cleanup;
			}
		}
	}

	{
		const char* rec_path = (kind == EMBR_INSTALL_FRESH) ? script_path : script_new_path;
		int fd;

		if (!ensure_parent_dirs(rec_path)) {
			printf("embr: failed to prepare db path '%s'\n", rec_path);
			goto cleanup;
		}

		panutisysf_mkfile(rec_path);
		fd = handle_open(rec_path);
		if (fd < 0) {
			printf("embr: failed to write package record '%s'\n", rec_path);
			goto cleanup;
		}
		
		{
			uint64_t zero = 0;
			panutisysf_resize(fd, &zero);
		}
		
		if (pkg_meta_size > 0 && !write_all_fd(fd, pkg_meta, pkg_meta_size)) {
			handle_close(fd);
			remove_file_if_exists(rec_path);
			printf("embr: failed to write package record '%s'\n", rec_path);
			goto cleanup;
		}
		
		handle_close(fd);
		record_written = true;
		record_is_new = (kind != EMBR_INSTALL_FRESH);
	}

	if (!use_root) {
		for (i = 0; i < script->count; i++) {
			const embr_pkg_cmd_t* cmd = &script->cmds[i];
			if (cmd->kind == EMBR_PKG_CMD_FILE || cmd->kind == EMBR_PKG_CMD_MKDIR) {
				break;
			}
			
			if (cmd->kind == EMBR_PKG_CMD_RUN) {
				int ec = -1;
				if (!run_pur_c(cmd->arg1, &ec)) {
					remove_file_if_exists(record_is_new ? script_new_path : script_path);
					goto cleanup;
				}
				
				if (ec != 0) {
					printf("embr: pre-install command failed (exit %d): ", ec);
					print_escaped(cmd->arg1);
					printf("\n");
					remove_file_if_exists(record_is_new ? script_new_path : script_path);
					goto cleanup;
				}
			}
		}
	}

	for (i = 0; i < script->count; i++) {
		const embr_pkg_cmd_t* cmd = &script->cmds[i];
		char target[EMBR_PKG_LINE_MAX];
		if (cmd->kind != EMBR_PKG_CMD_MKDIR) {
			continue;
		}
		
		if (!join_root_path(root, cmd->arg1, target, sizeof(target))) {
			printf("embr: target path is too long for '%s'\n", cmd->arg1);
			rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
			remove_file_if_exists(record_is_new ? script_new_path : script_path);
			goto cleanup;
		}

		if (!mkdir_p(target, created_dirs, &created_dir_count)) {
			dirent_entry_t ent;
			if (stat(target, &ent) != 0 || ent.type != INODE_DIR) {
				printf("embr: failed to create directory '%s'\n", target);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
		}
	}

	{
		embr_tar_file_ref_t* refs = NULL;
		size_t refs_count = 0;
		size_t ref_i = 0;

		for (i = 0; i < script->count; i++) {
			if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) refs_count++;
		}
		if (refs_count > 0) {
			refs = (embr_tar_file_ref_t*)calloc(refs_count, sizeof(*refs));
			if (!refs) {
				printf("embr: out of memory\n");
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
			
			for (i = 0; i < script->count; i++) {
				if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
					strncpy(refs[ref_i].name, script->cmds[i].arg1, sizeof(refs[ref_i].name) - 1);
					refs[ref_i].name[sizeof(refs[ref_i].name) - 1] = '\0';
					ref_i++;
				}
			}
			
			if (!embr_ustar_index_files(pkgpath, refs, refs_count)) {
				free(refs);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
		}

		ref_i = 0;
		for (i = 0; i < script->count; i++) {
			const embr_pkg_cmd_t* cmd = &script->cmds[i];
			dirent_entry_t ent;
			bool existed;
			char target[EMBR_PKG_LINE_MAX];
			char backup[EMBR_PKG_LINE_MAX];
			char tmp[EMBR_PKG_LINE_MAX];
			static const char suffix[] = ".embrtmp";
			size_t dlen;
			bool backed_up = false;

			if (cmd->kind != EMBR_PKG_CMD_FILE) {
				continue;
			}

			if (!join_root_path(root, cmd->arg2, target, sizeof(target))) {
				printf("embr: target path is too long for '%s'\n", cmd->arg2);
				free(refs);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				rollback_backups(backup_files, backup_dests, backup_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}

			existed = (stat(target, &ent) == 0);
			if (existed && ent.type != INODE_FILE) {
				printf("embr: '%s' exists and is not a regular file\n", target);
				free(refs);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				rollback_backups(backup_files, backup_dests, backup_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
			
			if (existed) {
				if (!make_backup_path(target, backup, sizeof(backup))) {
					printf("embr: backup path is too long for '%s'\n", target);
					free(refs);
					rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
					rollback_backups(backup_files, backup_dests, backup_count);
					remove_file_if_exists(record_is_new ? script_new_path : script_path);
					goto cleanup;
				}
				
				remove_file_if_exists(backup);
				if (panutisysf_rename(target, backup) != 0) {
					printf("embr: failed to back up existing file '%s'\n", target);
					free(refs);
					rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
					rollback_backups(backup_files, backup_dests, backup_count);
					remove_file_if_exists(record_is_new ? script_new_path : script_path);
					goto cleanup;
				}
				
				backed_up = true;
			}

			dlen = strlen(target);
			if (dlen + sizeof(suffix) > sizeof(tmp)) {
				printf("embr: destination path is too long: '%s'\n", target);
				if (backed_up) {
					(void)panutisysf_rename(backup, target);
				}
				
				free(refs);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				rollback_backups(backup_files, backup_dests, backup_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
			
			memcpy(tmp, target, dlen);
			memcpy(tmp + dlen, suffix, sizeof(suffix));

			if (!embr_ustar_extract_indexed_to_path(pkgpath, &refs[ref_i], tmp)) {
				remove_file_if_exists(tmp);
				if (backed_up) {
					panutisysf_rename(backup, target);
				}
				
				free(refs);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				rollback_backups(backup_files, backup_dests, backup_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}
			ref_i++;

			if (panutisysf_rename(tmp, target) != 0) {
				remove_file_if_exists(tmp);
				if (backed_up) {
					panutisysf_rename(backup, target);
				}
				
				free(refs);
				printf("embr: failed to install '%s'\n", target);
				rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
				rollback_backups(backup_files, backup_dests, backup_count);
				remove_file_if_exists(record_is_new ? script_new_path : script_path);
				goto cleanup;
			}

			if (backed_up) {
				if (backup_count < EMBR_PKG_MAX_FILES) {
					strcpy(backup_files[backup_count], backup);
					strcpy(backup_dests[backup_count], target);
					backup_count++;
				} else {
					panutisysf_unlink(target);
					panutisysf_rename(backup, target);
					free(refs);
					rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
					rollback_backups(backup_files, backup_dests, backup_count);
					remove_file_if_exists(record_is_new ? script_new_path : script_path);
					printf("embr: too many files to track backups\n");
					goto cleanup;
				}
			} else if (created_file_count < EMBR_PKG_MAX_FILES) {
				strcpy(created_files[created_file_count++], target);
			}
		}
		
		free(refs);
	}

	if (!use_root) {
		bool saw_file = false;
		for (i = 0; i < script->count; i++) {
			const embr_pkg_cmd_t* cmd = &script->cmds[i];
			if (cmd->kind == EMBR_PKG_CMD_FILE) {
				saw_file = true;
				continue;
			}
			
			if (saw_file && cmd->kind == EMBR_PKG_CMD_RUN) {
				int ec = -1;
				if (!run_pur_c(cmd->arg1, &ec) || ec != 0) {
					if (ec >= 0) {
						printf("embr: post-install command failed (exit %d): ", ec);
					} else {
						printf("embr: post-install command failed: ");
					}
					
					print_escaped(cmd->arg1);
					printf("\n");
					printf("embr: rolling back installation changes\n");
					rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
					rollback_backups(backup_files, backup_dests, backup_count);
					if (record_is_new) {
						remove_file_if_exists(script_new_path);
					} else {
						remove_file_if_exists(script_path);
					}
					
					panutisysf_unlink(info_path);
					goto cleanup;
				}
			}
		}
	}

	if (kind != EMBR_INSTALL_FRESH) {
		if (have_oldscript) {
			for (i = 0; i < oldscript->count; i++) {
				const embr_pkg_cmd_t* ocmd = &oldscript->cmds[i];
				char target[EMBR_PKG_LINE_MAX];
				if (ocmd->kind != EMBR_PKG_CMD_FILE) {
					continue;
				}
				
				if (!script_has_files(script, ocmd->arg2)) {
					if (!join_root_path(root, ocmd->arg2, target, sizeof(target))) {
						printf("embr: failed to compute old file path for '%s'\n", ocmd->arg2);
						continue;
					}
					
					remove_file_if_exists(target);
				}
			}
		}

		panutisysf_unlink(script_path);
		if (panutisysf_rename(script_new_path, script_path) != 0) {
			printf("embr: failed to activate new package record '%s'\n", script_path);
			printf("embr: package '%s' may be incomplete\n", info->name);
			panutisysf_unlink(info_path);
			goto cleanup;
		}
	}

	{
		int fd;

		panutisysf_mkfile(info_path);
		fd = handle_open(info_path);
		if (fd < 0) {
			printf("embr: failed to write package info '%s'\n", info_path);
			rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
			rollback_backups(backup_files, backup_dests, backup_count);
			goto cleanup;
		}
		
		{
			uint64_t zero = 0;
			panutisysf_resize(fd, &zero);
		}
		
		if (info_meta_size > 0 && !write_all_fd(fd, info_meta, info_meta_size)) {
			handle_close(fd);
			remove_file_if_exists(info_path);
			printf("embr: failed to write package info '%s'\n", info_path);
			rollback_created(created_files, created_file_count, created_dirs, created_dir_count);
			rollback_backups(backup_files, backup_dests, backup_count);
			goto cleanup;
		}
		
		handle_close(fd);
		info_written = true;
	}

	cleanup_backups(backup_files, backup_count);

	(void)record_written;
	(void)info_written;

	if (info->version[0] != '\0') {
		printf("installed: %s %s (pkgver %s)\n", info->name, info->version, info->pkgver_str);
	} else {
		printf("installed: %s %s\n", info->name, info->pkgver_str);
	}
	
	ok = true;

cleanup:
	free(pkg_meta);
	free(info_meta);
	free(info);
	free(script);
	free(oldscript);
	free(rooted);
	free(created_files);
	free(created_dirs);
	free(backup_files);
	free(backup_dests);
	return ok;
}
