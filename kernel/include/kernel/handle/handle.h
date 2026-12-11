/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_HANDLE_H
#define _KERNEL_HANDLE_H

#include <stddef.h>
#include <stdint.h>
#include <panuti/inode_type.h>
#include <panuti/mmap.h>

struct task;
struct inode;
struct wait_queue;

typedef struct {
	int (*open)(void* impl, void** out_impl);
	int (*read)(void* impl, void* buf, size_t len);
	int (*write)(void* impl, const void* buf, size_t len);
	int (*activate)(void* impl);
	int (*ready)(void* impl);
	struct wait_queue* (*waitq)(void* impl);
	int (*close)(void* impl, struct task* self);
	int (*resize)(void* impl, uint64_t new_size);
	int (*seek)(void* impl, int whence, int64_t offset);
	int (*mmap)(void* impl, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags, mmapf_flag_t type);
} handle_ops_t;

typedef struct {
	inode_type_t type;
	void* impl;
	const handle_ops_t* ops;
	struct inode* inode;
} handle_t;

#define MAX_HANDLES 1024

int op_not_supported_rw(void* impl, void* buf, size_t len);
int op_not_supported_w(void* impl, const void* buf, size_t len);
int op_not_supported_act(void* impl);
int op_not_supported_rdy(void* impl);
struct wait_queue* op_not_supported_waitq(void* impl);
int op_not_supported_close(void* impl, struct task* self);
int op_not_supported_resize(void* impl, uint64_t new_size);
int op_not_supported_seek(void* impl, int whence, int64_t offset);
int op_seek_ignore(void* impl, int whence, int64_t offset);

int handle_alloc(struct task* t, inode_type_t type);
void handle_free(struct task* t, int fd);
bool handle_build(const char* path, handle_t* out);

#endif