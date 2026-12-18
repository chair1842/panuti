/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "instdb.h"
#include <panuti/dirent.h>
#include <panuti/handle.h>
#include <panuti/stat.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool path_join2(char* out, size_t outsz, const char* a, const char* b) {
	size_t alen = strlen(a);
	size_t blen = strlen(b);
	size_t need = alen + 1 + blen + 1;

	if (need > outsz) {
		printf("embr: path is too long: '%s/%s'\n", a, b);
		return false;
	}

	memcpy(out, a, alen);
	out[alen] = '/';
	memcpy(out + alen + 1, b, blen + 1);
	return true;
}

bool embr_db_dir_for_root(const char* root, char* out, size_t outsz) {
	size_t rlen = strlen(root);
	const char* suffix = EMBR_IPKG_SUBDIR;
	size_t slen = strlen(suffix);
	size_t need;

	while (rlen > 1 && root[rlen - 1] == '/') {
		rlen--;
	}

	if (rlen == 1 && root[0] == '/') {
		need = slen + 1;
		if (need > outsz) {
			return false;
		}
		
		memcpy(out, suffix, slen + 1);
		return true;
	}

	need = rlen + slen + 1;
	if (need > outsz) {
		return false;
	}

	memcpy(out, root, rlen);
	memcpy(out + rlen, suffix, slen + 1);
	return true;
}

static bool has_suffix(const char* s, const char* suffix) {
	size_t slen = strlen(s);
	size_t suflen = strlen(suffix);

	if (slen < suflen) {
		return false;
	}

	return strcmp(s + (slen - suflen), suffix) == 0;
}

bool embr_db_pkginfo_path(const char* dbdir, const char* name, char* out, size_t outsz) {
	char file[256];

	if (strlen(name) + strlen(".embrpkg.info") + 1 > sizeof(file)) {
		printf("embr: package name is too long: '%s'\n", name);
		return false;
	}

	strcpy(file, name);
	strcat(file, ".embrpkg.info");
	return path_join2(out, outsz, dbdir, file);
}

bool embr_db_pkgscript_path(const char* dbdir, const char* name, char* out, size_t outsz) {
	char file[256];

	if (strlen(name) + strlen(".embrpkg.pkg") + 1 > sizeof(file)) {
		printf("embr: package name is too long: '%s'\n", name);
		return false;
	}

	strcpy(file, name);
	strcat(file, ".embrpkg.pkg");
	return path_join2(out, outsz, dbdir, file);
}

static bool read_whole_file(const char* path, char** out_buf, size_t* out_size) {
	int fd;
	char* buf = NULL;
	size_t cap = 0;
	size_t len = 0;

	*out_buf = NULL;
	*out_size = 0;

	fd = handle_open(path);
	if (fd < 0) {
		printf("embr: could not open '%s'\n", path);
		return false;
	}

	for (;;) {
		char tmp[256];
		int n;
		char* nb;

		if (len + 1 >= cap) {
			size_t ncap = cap ? cap * 2 : 512;
			nb = (char*)realloc(buf, ncap);
			if (!nb) {
				printf("embr: out of memory reading '%s'\n", path);
				free(buf);
				handle_close(fd);
				return false;
			}
			
			buf = nb;
			cap = ncap;
		}

		n = handle_read(fd, tmp, sizeof(tmp));
		if (n < 0) {
			printf("embr: failed to read '%s' (error %d)\n", path, n);
			free(buf);
			handle_close(fd);
			return false;
		}		
		if (n == 0) {
			break;
		}

		if (len + (size_t)n + 1 > cap) {
			size_t ncap = cap;
			while (len + (size_t)n + 1 > ncap) {
				ncap *= 2;
			}
			
			nb = (char*)realloc(buf, ncap);
			if (!nb) {
				printf("embr: out of memory reading '%s'\n", path);
				free(buf);
				handle_close(fd);
				return false;
			}
			
			buf = nb;
			cap = ncap;
		}

		memcpy(buf + len, tmp, (size_t)n);
		len += (size_t)n;
	}

	handle_close(fd);

	if (!buf) {
		buf = (char*)malloc(1);
		if (!buf) {
			printf("embr: out of memory reading '%s'\n", path);
			return false;
		}
	}

	buf[len] = '\0';
	*out_buf = buf;
	*out_size = len;
	return true;
}

bool embr_db_read_info(const char* dbdir, const char* name, embr_pkginfo_t* out, bool* found) {
	char path[512];
	char* data = NULL;
	size_t size = 0;
	dirent_entry_t ent;
	bool ok;

	*found = false;

	if (!embr_db_pkginfo_path(dbdir, name, path, sizeof(path))) {
		printf("embr: package name is too long: '%s'\n", name);
		return false;
	}

	if (stat(path, &ent) != 0) {
		return true;
	}

	*found = true;

	if (!read_whole_file(path, &data, &size)) {
		printf("embr: could not read installed package info '%s'\n", path);
		return false;
	}

	ok = embr_pkginfo_parse(data, size, out, path);
	free(data);
	return ok;
}

bool embr_db_read_script(const char* dbdir, const char* name, embr_pkg_script_t* out, bool* found) {
	char path[512];
	char* data = NULL;
	size_t size = 0;
	dirent_entry_t ent;
	bool ok;

	*found = false;

	if (!embr_db_pkgscript_path(dbdir, name, path, sizeof(path))) {
		printf("embr: package name is too long: '%s'\n", name);
		return false;
	}

	if (stat(path, &ent) != 0) {
		return true;
	}

	*found = true;

	if (!read_whole_file(path, &data, &size)) {
		printf("embr: could not read installed package script '%s'\n", path);
		return false;
	}

	ok = embr_pkg_parse(data, size, out, path);
	free(data);
	return ok;
}

bool embr_db_check_state(
	const char* dbdir,
	const char* pkgname,
	long new_pkgver,
	bool reinstall,
	bool downgrade,
	embr_install_kind_t* kind_out
) {
	embr_pkginfo_t* oldinfo = (embr_pkginfo_t*)malloc(sizeof(*oldinfo));
	embr_pkg_script_t* oldscript = (embr_pkg_script_t*)malloc(sizeof(*oldscript));
	bool info_found = false;
	bool script_found = false;
	bool ok = false;

	if (!oldinfo || !oldscript) {
		printf("embr: out of memory\n");
		goto out;
	}

	*kind_out = EMBR_INSTALL_FRESH;

	if (!embr_db_read_info(dbdir, pkgname, oldinfo, &info_found)) {
		return false;
	}

	if (!embr_db_read_script(dbdir, pkgname, oldscript, &script_found)) {
		return false;
	}

	if (script_found && !info_found) {
		printf(
			"embr: package '%s' appears half-installed (%s exists but info is missing)\n",
			pkgname, dbdir
		);
		
		printf("embr: clean up the half-install before installing\n");
		goto out;
	}

	if (!info_found) {
		*kind_out = EMBR_INSTALL_FRESH;
		ok = true;
		goto out;
	}

	if (new_pkgver < oldinfo->pkgver) {
		if (!downgrade) {
			printf(
				"embr: package '%s' is already installed (pkgver %s), refusing downgrade to pkgver %ld\n",
				pkgname, oldinfo->pkgver_str,
				new_pkgver
			);
			
			printf("embr: use --downgrade to confirm\n");
			goto out;
		}
		*kind_out = EMBR_INSTALL_DOWNGRADE;
		ok = true;
		goto out;
	}

	if (new_pkgver == oldinfo->pkgver) {
		if (!reinstall) {
			printf("embr: package '%s' is already installed at pkgver %s\n", pkgname, oldinfo->pkgver_str);
			printf("embr: use --reinstall to reinstall\n");
			goto out;
		}
		
		*kind_out = EMBR_INSTALL_REINSTALL;
		ok = true;
		goto out;
	}

	*kind_out = EMBR_INSTALL_UPGRADE;
	ok = true;

out:
	free(oldinfo);
	free(oldscript);
	return ok;
}

static bool join_root_path_db(const char* root, const char* dest, char* out, size_t outsz) {
	size_t rlen = strlen(root);
	size_t dlen = strlen(dest);
	size_t need;

	if (!root || !dest || dest[0] != '/') {
		printf(
			"embr: invalid root/destination path (root='%s', dest='%s')\n",
			root ? root : "(null)",
			dest ? dest : "(null)"
		);
		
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
	memcpy(out + rlen, dest, dlen + 1);
	return true;
}

static bool pkg_owns_dest(
	const char* dbdir,
	const char* pkgname,
	const char* dest,
	const char* root,
	bool* owned_out,
	bool* ok_out
) {
	embr_pkg_script_t* script = (embr_pkg_script_t*)malloc(sizeof(*script));
	bool found = false;
	bool result = false;
	size_t i;

	*owned_out = false;
	*ok_out = true;

	if (!script) {
		printf("embr: out of memory\n");
		*ok_out = false;
		return false;
	}

	if (!embr_db_read_script(dbdir, pkgname, script, &found)) {
		*ok_out = false;
		goto out;
	}

	if (!found) {
		goto out;
	}

	for (i = 0; i < script->count; i++) {
		if (script->cmds[i].kind == EMBR_PKG_CMD_FILE) {
			char owned[EMBR_PKG_LINE_MAX];

			if (root) {
				if (!join_root_path_db(root, script->cmds[i].arg2, owned, sizeof(owned))) {
					printf(
						"embr: failed to compute installed path for '%s' in package '%s'\n",
						script->cmds[i].arg2, pkgname
					);
					
					*ok_out = false;
					goto out;
				}
				if (strcmp(owned, dest) == 0) {
					*owned_out = true;
					result = true;
					goto out;
				}
			} else if (strcmp(script->cmds[i].arg2, dest) == 0) {
				*owned_out = true;
				result = true;
				goto out;
			}
		}
	}

out:
	free(script);
	return result;
}

static bool owner_of_dest(
	const char* dbdir,
	const char* self_name,
	const char* dest,
	const char* root,
	char* owner_out,
	size_t owner_out_sz
) {
	int fd;
	dirent_entry_t ent;
	int rc;

	owner_out[0] = '\0';

	fd = handle_open(dbdir);
	if (fd < 0) {
		return true;
	}

	while ((rc = readdir(fd, &ent)) == 0) {
		char name[256];
		size_t len;
		bool owned = false;
		bool ok = true;

		if (!has_suffix(ent.name, ".embrpkg.pkg")) {
			continue;
		}

		len = strlen(ent.name) - strlen(".embrpkg.pkg");
		if (len >= sizeof(name)) {
			printf("embr: installed package record name is too long in '%s'\n", dbdir);
			handle_close(fd);
			return false;
		}

		memcpy(name, ent.name, len);
		name[len] = '\0';

		if (strcmp(name, self_name) == 0) {
			continue;
		}

		pkg_owns_dest(dbdir, name, dest, root, &owned, &ok);
		if (!ok) {
			handle_close(fd);
			return false;
		}
		
		if (owned) {
			size_t n = strlen(name);
			if (n >= owner_out_sz) {
				n = owner_out_sz - 1;
			}
			
			memcpy(owner_out, name, n);
			owner_out[n] = '\0';
			handle_close(fd);
			return true;
		}
	}

	handle_close(fd);
	if (rc < 0) {
		printf("embr: failed to read package db '%s'\n", dbdir);
		return false;
	}
	
	return true;
}

static bool parent_path(const char* path, char* out, size_t outsz) {
	size_t len = strlen(path);
	size_t i;

	if (len == 0 || len >= outsz) {
		printf("embr: invalid path for parent resolution: '%s'\n", path ? path : "(null)");
		return false;
	}

	strcpy(out, path);

	i = strlen(out);
	while (i > 1 && out[i - 1] == '/') {
		out[i - 1] = '\0';
		i--;
	}

	while (i > 0 && out[i - 1] != '/') {
		i--;
	}

	if (i == 0) {
		printf("embr: invalid path for parent resolution: '%s'\n", path);
		return false;
	}

	if (i == 1) {
		out[1] = '\0';
		return true;
	}

	out[i - 1] = '\0';
	return true;
}

static bool path_is_or_within(const char* path, const char* dir) {
	size_t dlen = strlen(dir);

	if (strcmp(path, dir) == 0) {
		return true;
	}

	if (dlen == 1 && dir[0] == '/') {
		return path[0] == '/';
	}

	return strncmp(path, dir, dlen) == 0 && path[dlen] == '/';
}

static bool mkdir_planned_before(const embr_pkg_script_t* script, size_t index, const char* path) {
	size_t i;

	for (i = 0; i < index; i++) {
		const char* m;
		size_t mlen;
		size_t plen;

		if (script->cmds[i].kind != EMBR_PKG_CMD_MKDIR) {
			continue;
		}

		m = script->cmds[i].arg1;
		if (strcmp(m, path) == 0) {
			return true;
		}

		mlen = strlen(m);
		plen = strlen(path);
		if (plen < mlen) {
			if (plen == 1 && path[0] == '/') {
				return true;
			}
			
			if (strncmp(m, path, plen) == 0 && m[plen] == '/') {
				return true;
			}
		}

		(void)path_is_or_within;
	}

	return false;
}

bool embr_db_check_conflicts(
	const char* dbdir,
	const char* pkgname,
	const embr_pkg_script_t* script,
	const char* root
) {
	size_t i;

	for (i = 0; i < script->count; i++) {
		const embr_pkg_cmd_t* cmd = &script->cmds[i];

		if (cmd->kind == EMBR_PKG_CMD_FILE) {
			dirent_entry_t ent;
			char owner[256];
			char parent[EMBR_PKG_LINE_MAX];

			if (stat(cmd->arg2, &ent) == 0) {
				bool self_owned = false;
				bool ok = true;
				owner[0] = '\0';
				if (!owner_of_dest(dbdir, pkgname, cmd->arg2, root, owner, sizeof(owner))) {
					printf("embr: failed to check ownership for '%s'\n", cmd->arg2);
					return false;
				}

				if (owner[0] == '\0') {
					(void)pkg_owns_dest(dbdir, pkgname, cmd->arg2, root, &self_owned, &ok);
					if (!ok) {
						printf("embr: failed to check ownership for '%s'\n", cmd->arg2);
						return false;
					}
					if (!self_owned) {
						printf("embr: conflict: '%s' already exists and is not owned by '%s'\n", cmd->arg2, pkgname);
						return false;
					}
				} else {
					printf("embr: conflict: '%s' is owned by '%s'\n", cmd->arg2, owner);
					return false;
				}
			}

			if (!parent_path(cmd->arg2, parent, sizeof(parent))) {
				printf("embr: invalid destination path '%s'\n", cmd->arg2);
				return false;
			}

			if (stat(parent, &ent) != 0) {
				if (!mkdir_planned_before(script, i, parent)) {
					printf("embr: destination parent does not exist: '%s' (for '%s')\n", parent, cmd->arg2);
					return false;
				}
			}
		}
	}

	return true;
}

static bool dep_is_installed(const char* dbdir, const char* name) {
	embr_pkginfo_t info;
	bool found = false;

	if (!embr_db_read_info(dbdir, name, &info, &found)) {
		return false;
	}

	return found;
}

bool embr_db_check_deps(const char* dbdir, const char* requires) {
	char buf[EMBR_FIELD_MAX];
	size_t i = 0;

	if (!requires || requires[0] == '\0') {
		return true;
	}

	strncpy(buf, requires, sizeof(buf) - 1);
	buf[sizeof(buf) - 1] = '\0';

	while (buf[i]) {
		char* tok;
		size_t start = i;

		while (buf[start] == ' ' || buf[start] == '\t') {
			start++;
		}
		
		if (buf[start] == '\0') {
			break;
		}

		i = start;
		while (buf[i] && buf[i] != ' ' && buf[i] != '\t') {
			i++;
		}
		
		if (buf[i]) {
			buf[i++] = '\0';
		}

		tok = &buf[start];
		if (tok[0] == '\0') {
			continue;
		}

		if (!dep_is_installed(dbdir, tok)) {
			printf("embr: missing dependency '%s'\n", tok);
			return false;
		}
	}

	return true;
}

bool embr_db_list(const char* dbdir) {
	int fd;
	dirent_entry_t ent;
	int rc;
	bool any = false;

	fd = handle_open(dbdir);
	if (fd < 0) {
		printf("no installed packages\n");
		return true;
	}

	while ((rc = readdir(fd, &ent)) == 0) {
		char name[256];
		size_t len;
		embr_pkginfo_t info;
		bool found = false;

		if (!has_suffix(ent.name, ".embrpkg.info")) {
			continue;
		}

		len = strlen(ent.name) - strlen(".embrpkg.info");
		if (len >= sizeof(name)) {
			continue;
		}

		memcpy(name, ent.name, len);
		name[len] = '\0';

		if (!embr_db_read_info(dbdir, name, &info, &found) || !found) {
			printf("%s (invalid installed info)\n", name);
			any = true;
			continue;
		}

		if (info.version[0] != '\0') {
			printf("%s %s (pkgver %s)\n", info.name, info.version, info.pkgver_str);
		} else {
			printf("%s %s\n", info.name, info.pkgver_str);
		}
		
		any = true;
	}

	handle_close(fd);

	if (rc < 0) {
		printf("embr: failed to read package db '%s'\n", dbdir);
		return false;
	}

	if (!any) {
		printf("no installed packages\n");
	}

	return true;
}
