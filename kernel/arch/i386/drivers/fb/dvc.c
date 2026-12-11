/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/fb/fb.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <panuti/errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <kernel/fb/dvc.h>
#include <kernel/fbcon/fbcon.h>
#include <kernel/memman/filemap.h>
#include <kernel/memman/layout.h>
#include <kernel/sched/sched.h>

typedef struct {
	char text[32];
	size_t len;
	size_t pos;
} fb_info_handle_t;

struct fb_info_sink {
	char* p;
	int n;
	int cap;
};

static void fb_info_putchar(char c, void* extra) {
	struct fb_info_sink* s = (struct fb_info_sink*)extra;
	if (s->n < s->cap - 1) {
		s->p[s->n] = c;
	}
	s->n++;
}

static void fb_info_make(fb_info_handle_t* h, unsigned long long value) {
	struct fb_info_sink sink = { h->text, 0, (int)sizeof(h->text) };
	fctprintf(fb_info_putchar, &sink, "%llu\n", value);
	
	h->len = (size_t)sink.n;
	if (h->len >= sizeof(h->text)) {
		h->len = sizeof(h->text) - 1;
	}
	
	h->text[h->len] = '\0';
	h->pos = 0;
}

static int fb_u32_open(void* impl, void** out_impl) {
	uintptr_t kind = (uintptr_t)impl;
	fb_info_handle_t* h = kmalloc(sizeof(*h), alignof(fb_info_handle_t));
	if (!h) {
		return PANUTIERRNO_PLAINERR;
	}

	unsigned long long v = 0;
	switch (kind) {
		case 0:
			v = kernel_fb.width;
			break;
		case 1:
			v = kernel_fb.height;
			break;
		case 2:
			v = kernel_fb.pitch;
			break;
		case 3:
			v = kernel_fb.bpp;
			break;
		case 4:
			v = kernel_fb.red_pos;
			break;
		case 5:
			v = kernel_fb.red_size;
			break;
		case 6:
			v = kernel_fb.green_pos;
			break;
		case 7:
			v = kernel_fb.green_size;
			break;
		case 8:
			v = kernel_fb.blue_pos;
			break;
		case 9:
			v = kernel_fb.blue_size;
			break;
		default:
			v = 0;
			break;
	}

	fb_info_make(h, v);

	*out_impl = h;
	return 0;
}

static int fb_info_read(void* impl, void* buf, size_t len) {
	fb_info_handle_t* h = (fb_info_handle_t*)impl;
	if (h->pos >= h->len) {
		return 0;
	}

	size_t avail = h->len - h->pos;
	size_t n = (avail < len) ? avail : len;
	
	memcpy(buf, h->text + h->pos, n);
	h->pos += n;
	
	return (int)n;
}

static int fb_info_close(void* impl, struct task* self) {
	(void)self;
	kfree(impl);
	return 0;
}

static const handle_ops_t fb_info_ops = {
	.open = fb_u32_open,
	.read = fb_info_read,
	.write = op_not_supported_w,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.close = fb_info_close,
};

typedef struct {
	size_t pos;
} fb_data_handle_t;

static int fb_data_open_count;
static int fb_data_map_count;

int fb_dvc_held(void) {
	return fb_data_open_count > 0;
}

static int fb_data_open(void* impl, void** out_impl) {
	(void)impl;
	if (!kernel_fb.back || kernel_fb.size == 0) {
		return PANUTIERRNO_PLAINERR;
	}
	
	if (fb_data_open_count > 0) {
		return PANUTIERRNO_BUSY;
	}

	fb_data_handle_t* h = kmalloc(sizeof(*h), alignof(fb_data_handle_t));
	if (!h) {
		return PANUTIERRNO_PLAINERR;
	}

	h->pos = 0;
	fb_data_open_count++;
	*out_impl = h;
	return 0;
}

static int fb_data_read(void* impl, void* buf, size_t len) {
	fb_data_handle_t* h = (fb_data_handle_t*)impl;
	if (!kernel_fb.back || h->pos >= kernel_fb.size) {
		return 0;
	}

	size_t avail = kernel_fb.size - h->pos;
	size_t n = (avail < len) ? avail : len;
	
	memcpy(buf, kernel_fb.back + h->pos, n);
	h->pos += n;
	
	return (int)n;
}

static void fb_data_mark_written(size_t pos, size_t n) {
	if (n == 0 || kernel_fb.pitch == 0) {
		return;
	}

	size_t last = pos + n - 1;
	size_t y0 = pos / kernel_fb.pitch;
	size_t y1 = last / kernel_fb.pitch;

	size_t x0 = 0;
	size_t x1 = kernel_fb.width;
	if (y0 == y1) {
		x0 = (pos % kernel_fb.pitch) / 4;
		x1 = (last % kernel_fb.pitch) / 4 + 1;
	}

	fb_mark_dirty((int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0 + 1));
}

static int fb_data_write(void* impl, const void* buf, size_t len) {
	fb_data_handle_t* h = (fb_data_handle_t*)impl;
	if (!kernel_fb.back || h->pos >= kernel_fb.size) {
		return 0;
	}

	size_t avail = kernel_fb.size - h->pos;
	size_t n = (avail < len) ? avail : len;
	
	memcpy(kernel_fb.back + h->pos, buf, n);
	fb_data_mark_written(h->pos, n);
	h->pos += n;
	
	return (int)n;
}

static int fb_data_seek(void* impl, int whence, int64_t offset) {
	fb_data_handle_t* h = (fb_data_handle_t*)impl;
	int64_t base = 0;
	
	if (whence == 0) {
		base = 0;
	} else if (whence == 1) {
		base = (int64_t)h->pos;
	} else if (whence == 2) {
		base = (int64_t)kernel_fb.size;
	} else {
		return PANUTIERRNO_INVALIDARG;
	}

	int64_t np = base + offset;
	if (np < 0 || (size_t)np > kernel_fb.size) {
		return PANUTIERRNO_INVALIDARG;
	}

	h->pos = (size_t)np;
	return 0;
}

static void fb_data_unref(void) {
	if (fb_data_open_count > 0) {
		fb_data_open_count--;
	}

	if (fb_data_open_count == 0) {
		fbcon_release();
	}
}

static int fb_data_close(void* impl, struct task* self) {
	(void)self;
	kfree(impl);
	fb_data_unref();
	return 0;
}

static void fb_data_unmap(void* impl) {
	(void)impl;
	fb_data_map_count--;
	fb_data_unref();
}

static int fb_data_mmap(void* impl, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags, mmapf_flag_t type) {
	(void)impl;

	if (type != MMAPF_SHARED || !kernel_fb.back) {
		return PANUTIERRNO_INVALIDARG;
	}

	uint32_t fb_pages = ((uint32_t)kernel_fb.size + PAGE_MASK) / PAGE_SIZE;
	uint32_t first = offset / PAGE_SIZE;
	if (first >= fb_pages || npages > fb_pages - first) {
		return PANUTIERRNO_INVALIDARG;
	}

	int rc = filemap_map_device(sched_current(), kernel_fb.back + offset, base, npages, flags, fb_data_unmap, nullptr);
	if (rc == 0) {
		fb_data_open_count++;
		fb_data_map_count++;
	}

	return rc;
}

static const handle_ops_t fb_data_ops = {
	.open = fb_data_open,
	.read = fb_data_read,
	.write = fb_data_write,
	.activate = op_not_supported_act,
	.ready = op_not_supported_rdy,
	.close = fb_data_close,
	.resize = op_not_supported_resize,
	.seek = fb_data_seek,
	.mmap = fb_data_mmap,
};

static int fb_flip_open(void* impl, void** out_impl) {
	(void)impl;
	*out_impl = nullptr;
	return 0;
}

static int fb_flip_activate(void* impl) {
	(void)impl;

	if (fb_data_map_count > 0) {
		fb_flip_all();
	} else {
		fb_flip();
	}

	return PANUTIERRNO_PLAINSUCCESS;
}

static const handle_ops_t fb_flip_ops = {
	.open = fb_flip_open,
	.read = op_not_supported_rw,
	.write = op_not_supported_w,
	.activate = fb_flip_activate,
	.ready = op_not_supported_rdy,
	.close = op_not_supported_close,
};

void fb_dvc_init(void) {
	registry_mkdir("/dvc/fb");
	registry_add("/dvc/fb/data", INODE_DVC, nullptr, &fb_data_ops);
	registry_add("/dvc/fb/flip", INODE_POINT, nullptr, &fb_flip_ops);
	registry_add("/dvc/fb/width", INODE_DVC, (void*)(uintptr_t)0, &fb_info_ops);
	registry_add("/dvc/fb/height", INODE_DVC, (void*)(uintptr_t)1, &fb_info_ops);
	registry_add("/dvc/fb/pitch", INODE_DVC, (void*)(uintptr_t)2, &fb_info_ops);
	registry_add("/dvc/fb/bpp", INODE_DVC, (void*)(uintptr_t)3, &fb_info_ops);
	registry_add("/dvc/fb/red_pos", INODE_DVC, (void*)(uintptr_t)4, &fb_info_ops);
	registry_add("/dvc/fb/red_size", INODE_DVC, (void*)(uintptr_t)5, &fb_info_ops);
	registry_add("/dvc/fb/green_pos", INODE_DVC, (void*)(uintptr_t)6, &fb_info_ops);
	registry_add("/dvc/fb/green_size", INODE_DVC, (void*)(uintptr_t)7, &fb_info_ops);
	registry_add("/dvc/fb/blue_pos", INODE_DVC, (void*)(uintptr_t)8, &fb_info_ops);
	registry_add("/dvc/fb/blue_size", INODE_DVC, (void*)(uintptr_t)9, &fb_info_ops);
}
