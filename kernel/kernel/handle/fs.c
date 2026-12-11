/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/fs.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/filemap.h>
#include <kernel/sched/sched.h>
#include <kernel/memman/slab.h>
#include <panuti/errno.h>
#include <panuti/seek.h>
#include <kernel/handle/mount.h>

typedef struct fs_file {
	void* file_impl;
	const fs_ops_t* fs_ops;
	void* fs_impl;
	struct inode* node;
	size_t offset;
} fs_file_t;

static int fs_file_read(void* impl, void* buf, size_t len) {
	fs_file_t* f = (fs_file_t*)impl;
	int ret = f->fs_ops->read(f->file_impl, buf, len, f->offset);
	if (ret > 0) {
		f->offset += (size_t)ret;
	}
	
	return ret;
}

static int fs_file_write(void* impl, const void* buf, size_t len) {
	fs_file_t* f = (fs_file_t*)impl;
	int ret = f->fs_ops->write(f->file_impl, buf, len, f->offset);
	if (ret > 0) {
		f->offset += (size_t)ret;
	}
	
	return ret;
}

static int fs_file_activate(void* impl) {
	(void)impl;
	return -1;
}

static int fs_file_rdy(void* impl) {
	(void)impl;
	return -1;
}

static int fs_file_close(void* impl, struct task* self) {
	(void)self;
	fs_file_t* f = (fs_file_t*)impl;
	if (f->fs_ops->close) {
		f->fs_ops->close(f->file_impl);
	}
	
	kfree(f);
	return 0;
}

static int fs_file_seek(void* impl, int whence, int64_t offset) {
	fs_file_t* f = (fs_file_t*)impl;

	int64_t size = -1;
	if (f->fs_ops->getattr && f->node) {
		inode_attr_t attr;

		if (f->fs_ops->getattr(f->fs_impl, f->node, &attr) == 0 &&
		    (attr.valid & INODE_ATTR_SIZE)) {
			size = attr.size;
		}
	}

	int64_t base;
	switch (whence) {
	case SEEK_SET:
		base = 0;
		break;
	case SEEK_CUR:
		base = (int64_t)f->offset;
		break;
	case SEEK_END:
		if (size < 0) {
			return PANUTIERRNO_UNSUPPORTEDOP;
		}
		base = size;
		break;
	default:
		return PANUTIERRNO_INVALIDARG;
	}

	int64_t pos;
	if (offset > 0 && base > INT64_MAX - offset) {
		pos = INT64_MAX;
	} else {
		pos = base + offset;
	}
	if (pos < 0) {
		pos = 0;
	}

	uint64_t np = (uint64_t)pos;
	if (size >= 0 && np > (uint64_t)size) {
		np = (uint64_t)size;
	}
	if (np > SIZE_MAX) {
		np = SIZE_MAX;
	}

	f->offset = (size_t)np;
	return 0;
}

static int fs_file_resize(void* impl, uint64_t new_size) {
	fs_file_t* f = (fs_file_t*)impl;
	if (f->fs_ops->resize) {
		return f->fs_ops->resize(f->file_impl, new_size);
	}

	return PANUTIERRNO_UNSUPPORTEDOP;
}

static int fs_file_mmap(void* impl, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags, mmapf_flag_t type) {
	if (type == MMAPF_SHARED) {
		return filemap_map_shared(sched_current(), impl, base, npages, offset, flags);
	}

	return filemap_map_private(impl, base, npages, offset, flags);
}

const handle_ops_t fs_file_ops = {
	.read = fs_file_read,
	.write = fs_file_write,
	.resize = fs_file_resize,
	.seek = fs_file_seek,
	.activate = fs_file_activate,
	.ready = fs_file_rdy,
	.close = fs_file_close,
	.mmap = fs_file_mmap,
};

void* fs_open_file(void* fs_impl, const fs_ops_t* fs_ops, struct inode* node) {
	if (!fs_ops->open) {
		return nullptr;
	}

	void* file_impl = fs_ops->open(fs_impl, node);
	if (!file_impl) {
		return nullptr;
	}

	fs_file_t* f = kmalloc(sizeof(fs_file_t), alignof(fs_file_t));
	if (!f) {
		if (fs_ops->close) {
			fs_ops->close(file_impl);
		}
		
		return nullptr;
	}

	f->file_impl = file_impl;
	f->fs_ops = fs_ops;
	f->fs_impl = fs_impl;
	f->node = node;
	f->offset = 0;

	return f;
}

int fs_file_pread(void* impl, void* buf, size_t len, size_t offset) {
	fs_file_t* f = (fs_file_t*)impl;
	if (!f->fs_ops->read) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	return f->fs_ops->read(f->file_impl, buf, len, offset);
}

int fs_file_pwrite(void* impl, const void* buf, size_t len, size_t offset) {
	fs_file_t* f = (fs_file_t*)impl;
	if (!f->fs_ops->write) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	return f->fs_ops->write(f->file_impl, buf, len, offset);
}

int fs_file_size(void* impl, uint64_t* out) {
	fs_file_t* f = (fs_file_t*)impl;
	inode_attr_t attr;

	if (!f->fs_ops->getattr || !f->node ||
	    f->fs_ops->getattr(f->fs_impl, f->node, &attr) != 0 ||
	    !(attr.valid & INODE_ATTR_SIZE) || attr.size < 0) {
		return -1;
	}

	*out = (uint64_t)attr.size;
	return 0;
}

void* fs_file_reopen(void* impl) {
	fs_file_t* f = (fs_file_t*)impl;
	fs_file_t* copy = fs_open_file(f->fs_impl, f->fs_ops, f->node);
	if (!copy) {
		return nullptr;
	}

	inode_ref(copy->node);
	if (copy->node->mnt) {
		copy->node->mnt->refcount++;
	}

	return copy;
}

void fs_file_release(void* impl) {
	fs_file_t* f = (fs_file_t*)impl;
	struct inode* node = f->node;

	if (node->mnt && node->mnt->refcount > 0) {
		node->mnt->refcount--;
	}

	fs_file_close(f, nullptr);
	inode_unref(node);
}

struct inode* fs_file_node(void* impl) {
	return ((fs_file_t*)impl)->node;
}
