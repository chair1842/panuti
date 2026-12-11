/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/fs.h>
#include <kernel/handle/registry.h>
#include <kernel/irq.h>
#include <kernel/klog.h>
#include <kernel/memman/filemap.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/memman/slab.h>
#include <kernel/mem/usr.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <panuti/errno.h>
#include <string.h>

#define SHPAGE_BUCKETS 256

typedef struct shpage {
	struct shpage* next;
	inode_t* node;
	uint32_t offset;
	uint32_t frame;
	uint32_t refs;
} shpage_t;

typedef struct filemap_region {
	struct filemap_region* next;
	void* impl;
	void (*release)(void* impl);
	inode_t* node;
	uint32_t base;
	uint32_t offset;
	uint32_t npages;
	uint32_t live;
	shpage_t* pages[];
} filemap_region_t;

static shpage_t* shpages[SHPAGE_BUCKETS];
static shpage_t device_page;
static bool filemap_locked;

static void filemap_lock(void) {
	uint32_t flags = irq_save_disable();
	while (filemap_locked) {
		irq_restore(flags);
		sched_schedule();
		flags = irq_save_disable();
	}

	filemap_locked = true;
	irq_restore(flags);
}

static void filemap_unlock(void) {
	filemap_locked = false;
}

static uint32_t shpage_bucket(const inode_t* node, uint32_t offset) {
	return (((uint32_t)node >> 4) + offset / PAGE_SIZE) % SHPAGE_BUCKETS;
}

static shpage_t* shpage_find(const inode_t* node, uint32_t offset) {
	for (shpage_t* p = shpages[shpage_bucket(node, offset)]; p; p = p->next) {
		if (p->node == node && p->offset == offset) {
			return p;
		}
	}

	return nullptr;
}

static void shpage_unref(shpage_t* page) {
	if (--page->refs != 0) {
		return;
	}

	shpage_t** pp = &shpages[shpage_bucket(page->node, page->offset)];
	while (*pp != page) {
		pp = &(*pp)->next;
	}

	*pp = page->next;
	memman_free_frame(page->frame);
	kfree(page);
}

static int read_page(void* file, uint32_t virt, uint32_t offset) {
	uint32_t done = 0;

	while (done < PAGE_SIZE) {
		int n = fs_file_pread(file, (void*)(virt + done), PAGE_SIZE - done, offset + done);
		if (n < 0) {
			return PANUTIERRNO_PLAINERR;
		}

		if (n == 0) {
			break;
		}

		done += (uint32_t)n;
	}

	return 0;
}

// protection and also clears the dirty bit our own writes just set
static int load_page(void* file, uint32_t virt, uint32_t offset, uint32_t flags, uint32_t* frame_out) {
	uint32_t frame = memman_alloc_frame();
	if (!frame) {
		return PANUTIERRNO_NOMEM;
	}

	uint32_t tmp = MEMMAN_PRESENT | MEMMAN_RW | (flags & MEMMAN_SHARED);
	if (memman_map(virt, frame, tmp) != 0) {
		memman_free_frame(frame);
		return PANUTIERRNO_NOMEM;
	}

	memset((void*)virt, 0, PAGE_SIZE);

	int rc = read_page(file, virt, offset);
	if (rc != 0) {
		if (flags & MEMMAN_SHARED) {
			memman_unmap(virt);
			memman_free_frame(frame);
		}

		return rc;
	}

	memman_map(virt, frame, flags);
	*frame_out = frame;
	return 0;
}

int filemap_map_private(void* file, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags) {
	uint64_t size;
	if (fs_file_size(file, &size) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	for (uint32_t i = 0; i < npages && offset + (uint64_t)i * PAGE_SIZE < size; i++) {
		uint32_t frame;
		int rc = load_page(file, base + i * PAGE_SIZE, offset + i * PAGE_SIZE, flags, &frame);
		if (rc != 0) {
			return rc;
		}
	}

	return 0;
}

static void region_free(filemap_region_t* r) {
	if (r->release) {
		r->release(r->impl);
	} else {
		fs_file_release(r->impl);
	}

	kfree(r);
}

static void region_drop_page(filemap_region_t* r, uint32_t i) {
	shpage_t* page = r->pages[i];
	uint32_t virt = r->base + i * PAGE_SIZE;
	uint32_t offset = r->offset + i * PAGE_SIZE;
	uint64_t size;

	if (page == &device_page) {
		memman_unmap(virt);
		r->pages[i] = nullptr;
		r->live--;
		return;
	}

	if ((memman_get_pte(virt) & MEMMAN_DIRTY) &&
	    fs_file_size(r->impl, &size) == 0 && offset < size) {
		size_t len = PAGE_SIZE;
		if (size - offset < len) {
			len = (size_t)(size - offset);
		}

		if (fs_file_pwrite(r->impl, (const void*)virt, len, offset) != (int)len) {
			klog(KLOG_WARN, "filemap: writeback at offset %u failed\n", offset);
		}
	}

	memman_unmap(virt);
	shpage_unref(page);
	r->pages[i] = nullptr;
	r->live--;
}

int filemap_map_shared(task_t* t, void* file, uint32_t base, uint32_t npages, uint32_t offset, uint32_t flags) {
	filemap_region_t* r = kmalloc(sizeof(*r) + npages * sizeof(shpage_t*), alignof(filemap_region_t));
	if (!r) {
		return PANUTIERRNO_NOMEM;
	}

	r->impl = fs_file_reopen(file);
	if (!r->impl) {
		kfree(r);
		return PANUTIERRNO_PLAINERR;
	}

	r->release = nullptr;
	r->node = fs_file_node(r->impl);
	r->base = base;
	r->offset = offset;
	r->npages = npages;
	r->live = 0;
	memset(r->pages, 0, npages * sizeof(shpage_t*));

	flags |= MEMMAN_SHARED;
	int rc = 0;

	filemap_lock();

	for (uint32_t i = 0; i < npages; i++) {
		uint32_t virt = base + i * PAGE_SIZE;
		uint32_t off = offset + i * PAGE_SIZE;
		shpage_t* page = shpage_find(r->node, off);

		if (page) {
			if (memman_map(virt, page->frame, flags) != 0) {
				rc = PANUTIERRNO_NOMEM;
				break;
			}

			page->refs++;
		} else {
			page = kmalloc(sizeof(shpage_t), alignof(shpage_t));
			if (!page) {
				rc = PANUTIERRNO_NOMEM;
				break;
			}

			rc = load_page(r->impl, virt, off, flags, &page->frame);
			if (rc != 0) {
				kfree(page);
				break;
			}

			page->node = r->node;
			page->offset = off;
			page->refs = 1;

			uint32_t b = shpage_bucket(r->node, off);
			page->next = shpages[b];
			shpages[b] = page;
		}

		r->pages[i] = page;
		r->live++;
	}

	if (rc != 0) {
		for (uint32_t i = 0; i < npages; i++) {
			if (r->pages[i]) {
				region_drop_page(r, i);
			}
		}

		region_free(r);
	} else {
		r->next = t->maps;
		t->maps = r;
	}

	filemap_unlock();
	return rc;
}

int filemap_map_device(task_t* t, const void* kbuf, uint32_t base, uint32_t npages, uint32_t flags, void (*release)(void* impl), void* impl) {
	filemap_region_t* r = kmalloc(sizeof(*r) + npages * sizeof(shpage_t*), alignof(filemap_region_t));
	if (!r) {
		return PANUTIERRNO_NOMEM;
	}

	r->impl = impl;
	r->release = release;
	r->node = nullptr;
	r->base = base;
	r->offset = 0;
	r->npages = npages;
	r->live = npages;

	for (uint32_t i = 0; i < npages; i++) {
		uint32_t phys = memman_get_phys((uint32_t)kbuf + i * PAGE_SIZE);
		if (!phys || memman_map(base + i * PAGE_SIZE, phys, flags | MEMMAN_SHARED) != 0) {
			kfree(r);
			return PANUTIERRNO_NOMEM;
		}

		r->pages[i] = &device_page;
	}

	r->next = t->maps;
	t->maps = r;
	return 0;
}

void filemap_unmap(task_t* t, uint32_t addr, uint32_t npages) {
	if (!t || !t->maps) {
		return;
	}

	uint32_t end = addr + npages * PAGE_SIZE;

	filemap_lock();

	filemap_region_t** pp = &t->maps;
	while (*pp) {
		filemap_region_t* r = *pp;

		for (uint32_t i = 0; i < r->npages; i++) {
			uint32_t virt = r->base + i * PAGE_SIZE;
			if (virt >= addr && virt < end && r->pages[i]) {
				region_drop_page(r, i);
			}
		}

		if (r->live == 0) {
			*pp = r->next;
			region_free(r);
		} else {
			pp = &r->next;
		}
	}

	filemap_unlock();
}

void filemap_release_all(task_t* t) {
	filemap_unmap(t, USER_SPACE_BASE, (USER_SPACE_END - USER_SPACE_BASE) / PAGE_SIZE);
}
