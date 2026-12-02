/* SPDX-License-Identifier: BSD-3-Clause */

#include "copy.h"

#include <panuti/dirent.h>
#include <panuti/handle.h>
#include <panuti/inode_type.h>
#include <panuti/registry.h>
#include <panuti/stat.h>
#include <panuti/syscall/syscallsf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COPY_BUFSIZE 4096

static void copy_error(const char* what, const char* src, const char* dst) {
	printf("pinstall: copy: %s: %s -> %s\n", what, src, dst);
}

static char* join_path(const char* dir, const char* name) {
	size_t dir_len = strlen(dir);
	size_t name_len = strlen(name);
	char* out;
	size_t i;

	if (dir_len == 0) {
		out = malloc(name_len + 1);
		if (!out) {
			return NULL;
		}
		
		memcpy(out, name, name_len + 1);
		return out;
	}

	bool slash = dir[dir_len - 1] == '/';
	out = malloc(dir_len + name_len + (slash ? 0 : 1) + 1);
	if (!out) {
		return NULL;
	}

	memcpy(out, dir, dir_len);
	i = dir_len;

	if (!slash) {
		out[i++] = '/';
	}

	memcpy(out + i, name, name_len + 1);
	return out;
}

static int write_all(int fd, const char* data, size_t len) {
	size_t done = 0;

	while (done < len) {
		int n = handle_write(fd, data + done, len - done);

		if (n <= 0) {
			return -1;
		}

		done += (size_t)n;
	}

	return 0;
}

static int ensure_dir(const char* path) {
	dirent_entry_t entry;

	if (stat(path, &entry) == 0) {
		if (entry.type == INODE_DIR) {
			return 0;
		}

		copy_error("destination exists and is not a directory", path, path);
		return -1;
	}

	if (mkdir(path) == 0) {
		return 0;
	}

	if (stat(path, &entry) == 0 && entry.type == INODE_DIR) {
		return 0;
	}

	copy_error("could not create directory", path, path);
	return -1;
}

static int ensure_parents(const char* path) {
	size_t len = strlen(path);
	char* tmp = malloc(len + 1);

	if (!tmp) {
		return -1;
	}

	memcpy(tmp, path, len + 1);

	for (size_t i = 1; i < len; i++) {
		if (tmp[i] != '/') {
			continue;
		}

		tmp[i] = '\0';
		if (ensure_dir(tmp) != 0) {
			free(tmp);
			return -1;
		}
		
		tmp[i] = '/';
	}

	free(tmp);
	return 0;
}

static int copy_file(const char* src, const char* dst, size_t size, copy_status_fn on_file, void* user) {
	dirent_entry_t entry;
	int in;
	int out;
	int failed = 0;
	char buf[COPY_BUFSIZE];

	if (strcmp(src, dst) == 0) {
		copy_error("source and destination are the same file", src, dst);
		return -1;
	}

	if (stat(dst, &entry) == 0) {
		if (entry.type == INODE_DIR) {
			copy_error("destination is a directory", src, dst);
			return -1;
		}

		if (entry.type != INODE_FILE) {
			copy_error("destination is not a regular file", src, dst);
			return -1;
		}
	}

	if (ensure_parents(dst) != 0) {
		return -1;
	}

	in = handle_open(src);
	if (in < 0) {
		copy_error("could not open the source", src, dst);
		return -1;
	}

	out = handle_open(dst);
	if (out < 0) {
		mkfile(dst);
		out = handle_open(dst);
	}

	if (out < 0) {
		copy_error("could not open the destination", src, dst);
		handle_close(in);
		return -1;
	}

	uint64_t zero = 0;
	panutisysf_resize(out, &zero);

	for (;;) {
		int n = handle_read(in, buf, sizeof(buf));

		if (n < 0) {
			copy_error("could not read the source", src, dst);
			failed = 1;
			break;
		}

		if (n == 0) {
			break;
		}

		if (write_all(out, buf, (size_t)n) != 0) {
			copy_error("could not write the destination", src, dst);
			failed = 1;
			break;
		}
	}

	handle_close(in);
	handle_close(out);

	if (failed) {
		return -1;
	}

	if (on_file) {
		on_file(src, size, user);
	}

	return 0;
}

static int copy_dir(const char* src, const char* dst, copy_status_fn on_file, void* user) {
	int sfd = handle_open(src);
	int failed = 0;
	int rc;
	dirent_entry_t entry;

	if (sfd < 0) {
		copy_error("could not open the source directory", src, dst);
		return -1;
	}

	while ((rc = readdir(sfd, &entry)) == 0) {
		char* src_path;
		char* dst_path;

		if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) {
			continue;
		}

		src_path = join_path(src, entry.name);
		dst_path = join_path(dst, entry.name);

		if (!src_path || !dst_path) {
			copy_error("out of memory", src, dst);
			free(src_path);
			free(dst_path);
			failed = 1;
			continue;
		}

		if (entry.type == INODE_DIR) {
			if (ensure_dir(dst_path) != 0 ||
					copy_dir(src_path, dst_path, on_file, user) != 0) {
				failed = 1;
			}
		} else if (entry.type == INODE_FILE) {
			if (copy_file(src_path, dst_path, entry.size, on_file, user) != 0) {
				failed = 1;
			}
		}

		free(src_path);
		free(dst_path);
	}

	if (rc < 0) {
		copy_error("could not read the source directory", src, dst);
		failed = 1;
	}

	handle_close(sfd);
	return failed ? -1 : 0;
}

static bool path_is_within(const char* path, const char* dir) {
	size_t dir_len = strlen(dir);

	while (dir_len > 1 && dir[dir_len - 1] == '/') {
		dir_len--;
	}

	if (strncmp(path, dir, dir_len) != 0) {
		return false;
	}

	return path[dir_len] == '\0' || path[dir_len] == '/';
}

int recursive_copy_ex(const char* src, const char* dst, copy_status_fn on_file, void* user) {
	dirent_entry_t entry;

	if (!src || !dst || src[0] == '\0' || dst[0] == '\0') {
		printf("pinstall: copy: an empty path is not valid\n");
		return -1;
	}

	if (strcmp(src, dst) == 0) {
		printf("pinstall: copy: source and destination are the same\n");
		return -1;
	}

	if (src[0] == '/' && dst[0] == '/' && path_is_within(dst, src)) {
		printf("pinstall: copy: cannot copy %s into itself at %s\n", src, dst);
		return -1;
	}

	if (stat(src, &entry) != 0) {
		printf("pinstall: copy: %s does not exist\n", src);
		return -1;
	}

	if (entry.type == INODE_DIR) {
		if (ensure_dir(dst) != 0) {
			return -1;
		}

		return copy_dir(src, dst, on_file, user);
	}

	if (entry.type == INODE_FILE) {
		return copy_file(src, dst, entry.size, on_file, user);
	}

	printf("pinstall: copy: %s is not a file or directory\n", src);
	return -1;
}

int recursive_copy(const char* src, const char* dst) {
	return recursive_copy_ex(src, dst, NULL, NULL);
}
