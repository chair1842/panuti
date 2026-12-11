/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_HANDLE_FS_H
#define _KERNEL_HANDLE_FS_H

#include <stddef.h>
#include <stdint.h>
#include <panuti/inode_type.h>
#include <kernel/handle/handle.h>
#include <panuti/dirent.h>

struct inode;
struct inode_attr;

typedef struct fs_ops {
	struct inode* (*lookup)(void* fs_impl, struct inode* dir, const char* name, size_t len);
	int (*create)(void* fs_impl, struct inode* dir, const char* name, size_t len, inode_type_t type);
	int (*unlink)(void* fs_impl, struct inode* dir, const char* name, size_t len);
	int (*rename)(void* fs_impl, struct inode* old_dir, const char* old_name, size_t old_len, struct inode* new_dir, const char* new_name, size_t new_len);
	int (*link)(void* fs_impl, struct inode* target, struct inode* dir, const char* name, size_t len);
	void* (*open)(void* fs_impl, struct inode* node);
	int (*read)(void* file_impl, void* buf, size_t len, size_t offset);
	int (*write)(void* file_impl, const void* buf, size_t len, size_t offset);
	int (*readdir)(void* fs_impl, struct inode* dir, dirent_entry_t* out, size_t* cursor);
	void (*close)(void* file_impl);
	void (*finish)(void* fs_impl);
	int (*resize)(void* file_impl, uint64_t new_size);
	int (*getattr)(void* fs_impl, struct inode* node, struct inode_attr* attr);
	int (*setattr)(void* fs_impl, struct inode* node, const struct inode_attr*, uint32_t mask);
	int (*sync)(void* fs_impl);
} fs_ops_t;

extern const handle_ops_t fs_file_ops;

void* fs_open_file(void* fs_impl, const fs_ops_t* fs_ops, struct inode* node);

// positional I/O on a file handle's impl, the handle offset is left alone
int fs_file_pread(void* impl, void* buf, size_t len, size_t offset);
int fs_file_pwrite(void* impl, const void* buf, size_t len, size_t offset);
int fs_file_size(void* impl, uint64_t* out);

// a second, independent open of the same file that can outlive the fd. it pins
// the inode and the mount until fs_file_release()
void* fs_file_reopen(void* impl);
void fs_file_release(void* impl);
struct inode* fs_file_node(void* impl);

#endif
