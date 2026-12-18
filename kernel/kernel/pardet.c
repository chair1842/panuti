/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/pardet.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <kernel/block/block.h>
#include <kernel/handle/handle.h>
#include <kernel/handle/point.h>
#include <kernel/handle/registry.h>
#include <kernel/memman/slab.h>
#include <kernel/klog.h>
#include <panuti/errno.h>
#include <panuti/inode_type.h>

#define MBR_SIZE 512
#define MBR_SIGNATURE 0xAA55
#define MBR_TABLE_OFFSET 0x1BE
#define MBR_ENTRY_SIZE 16
#define MBR_MAX_PARTITIONS 4

#define MBR_TYPE_EMPTY 0x00
#define MBR_TYPE_GPT_PROTECTIVE 0xEE

typedef struct {
	block_dev_t* parent;
	uint64_t start_lba;
	uint64_t block_count;
} pardet_partition_t;

static point_t pardetr_point;

static inline uint32_t read_le32(const uint8_t* p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int part_read(void* impl, uint64_t block, void* buf, size_t count) {
	pardet_partition_t* part = (pardet_partition_t*)impl;
	if (block + count > part->block_count) {
		return BLOCK_ERR_INVAL;
	}
	return part->parent->ops->read(part->parent->impl, part->start_lba + block, buf, count);
}

static int part_write(void* impl, uint64_t block, const void* buf, size_t count) {
	pardet_partition_t* part = (pardet_partition_t*)impl;
	if (block + count > part->block_count) {
		return BLOCK_ERR_INVAL;
	}
	
	return part->parent->ops->write(part->parent->impl, part->start_lba + block, buf, count);
}

static uint64_t part_count(void* impl) {
	return ((pardet_partition_t*)impl)->block_count;
}

static int part_flush(void* impl) {
	pardet_partition_t* part = (pardet_partition_t*)impl;
	return block_flush(part->parent);
}

static const block_ops_t part_ops = {
	.read = part_read,
	.write = part_write,
	.count = part_count,
	.flush = part_flush,
};

static int pardet_register_partition(const char* path, block_dev_t* disk, uint64_t start, uint64_t count) {
	inode_t* n = registry_find(path);
	block_dev_t* dev;
	pardet_partition_t* part;

	if (n) {
		if (n->type != INODE_BLOCK || n->ops != &block_handle_ops) {
			return 0;
		}

		dev = (block_dev_t*)n->impl;
		if (!dev || dev->ops != &part_ops || !dev->impl) {
			return 0;
		}

		part = (pardet_partition_t*)dev->impl;
	} else {
		part = kmalloc(sizeof(pardet_partition_t), alignof(pardet_partition_t));
		if (!part) {
			return 0;
		}

		dev = block_register(path, &part_ops, part, disk->block_size, count);
		if (!dev) {
			kfree(part);
			return 0;
		}
	}

	part->parent = disk;
	part->start_lba = start;
	part->block_count = count;
	dev->block_size = disk->block_size;
	dev->block_count = count;
	return 1;
}

static int pardet_scan(const char* blkdev, uint8_t* present) {
	if (!blkdev) {
		return -1;
	}

	if (present) {
		*present = 0;
	}

	block_dev_t* disk = block_find(blkdev);
	if (!disk || !disk->ops || !disk->ops->read) {
		return -1;
	}

	uint8_t mbr[MBR_SIZE];
	if (disk->ops->read(disk->impl, 0, mbr, 1) != BLOCK_OK) {
		return -1;
	}

	uint16_t signature = (uint16_t)mbr[510] | ((uint16_t)mbr[511] << 8);
	if (signature != MBR_SIGNATURE) {
		return 0;
	}

	size_t dlen = strlen(blkdev);
	int registered = 0;

	if (dlen + 3 >= REG_MAX_NAME_LEN) {
		return 0;
	}

	for (int i = 0; i < MBR_MAX_PARTITIONS; i++) {
		const uint8_t* entry = mbr + MBR_TABLE_OFFSET + i * MBR_ENTRY_SIZE;

		uint8_t status = entry[0];
		uint8_t type = entry[4];
		uint32_t start = read_le32(entry + 8);
		uint32_t count = read_le32(entry + 12);

		if (type == MBR_TYPE_EMPTY || type == MBR_TYPE_GPT_PROTECTIVE) {
			continue;
		}

		// 0x00 for a plain primary, 0x80 for a bootable one
		if (status != 0x00 && status != 0x80) {
			continue;
		}

		if (count == 0) {
			continue;
		}

		if ((uint64_t)start + count > disk->block_count) {
			klog(KLOG_WARN, "pardet: %s p%d claims sectors %u..%u, past the end of the disk\n",
					blkdev, i + 1, start, (uint32_t)((uint64_t)start + count));
			continue;
		}

		char path[REG_MAX_NAME_LEN];
		memcpy(path, blkdev, dlen);
		path[dlen] = 'p';
		path[dlen + 1] = (char)('1' + i);
		path[dlen + 2] = '\0';

		if (!pardet_register_partition(path, disk, start, count)) {
			break;
		}

		klog(KLOG_INFO, "pardet: %s type 0x%02x, %u sectors at lba %u\n", path, type, count, start);
		if (present) {
			*present |= (uint8_t)(1u << i);
		}
		registered++;
	}

	return registered;
}

int pardet_create_partitions(const char* blkdev) {
	return pardet_scan(blkdev, nullptr);
}

static bool pardet_is_dot_name(const char* name, size_t len) {
	return (len == 1 && name[0] == '.') || (len == 2 && name[0] == '.' && name[1] == '.');
}

static void pardet_unlink_stale(inode_t* dir, const char* name, size_t len, uint8_t present) {
	if (len + 2 >= REG_MAX_NAME_LEN) {
		return;
	}

	char part_name[REG_MAX_NAME_LEN];
	memcpy(part_name, name, len);

	for (int i = 0; i < MBR_MAX_PARTITIONS; i++) {
		if (present & (uint8_t)(1u << i)) {
			continue;
		}

		part_name[len] = 'p';
		part_name[len + 1] = (char)('1' + i);
		part_name[len + 2] = '\0';

		dirent_t* d = registry_finddirent(dir, part_name, len + 2);
		if (!d || !d->inode || d->inode->type != INODE_BLOCK) {
			continue;
		}

		block_dev_t* dev = (block_dev_t*)d->inode->impl;
		if (!dev || dev->ops != &part_ops) {
			continue;
		}

		registry_unlink(dir, part_name, len + 2);
	}
}

static void pardet_rescan_prefix(const char* base) {
	inode_t* dir = registry_find(base);
	if (!dir || dir->type != INODE_DIR) {
		return;
	}

	size_t base_len = strlen(base);

	for (dirent_t* d = dir->children; d; d = d->next) {
		if (!d->name || d->name_len == 0 || d->name_len >= REG_MAX_NAME_LEN ||
			pardet_is_dot_name(d->name, d->name_len)) {
			continue;
		}

		inode_t* n = d->inode;
		if (!n || n->type != INODE_BLOCK || n->ops != &block_handle_ops) {
			continue;
		}

		block_dev_t* dev = (block_dev_t*)n->impl;
		if (!dev || dev->ops == &part_ops) {
			continue;
		}

		char path[REG_MAX_NAME_LEN + 32];
		if (base_len + 1 + d->name_len >= sizeof(path)) {
			continue;
		}

		memcpy(path, base, base_len);
		path[base_len] = '/';
		memcpy(path + base_len + 1, d->name, d->name_len + 1);

		uint8_t present = 0;
		pardet_scan(path, &present);
		pardet_unlink_stale(dir, d->name, d->name_len, present);
	}
}

void pardet_rescan(void) {
	pardet_rescan_prefix("/dvc/ide");
	pardet_rescan_prefix("/dvc/ahci");
}

static int pardetr_open(void* impl, void** out_impl) {
	return point_ops.open(impl, out_impl);
}

static int pardetr_close(void* impl, struct task* self) {
	return point_ops.close(impl, self);
}

static int pardetr_ready(void* impl) {
	return point_ops.ready(impl);
}

static wait_queue_t* pardetr_waitq(void* impl) {
	return point_ops.waitq(impl);
}

static int pardetr_activate(void* impl) {
	point_handle_t* h = (point_handle_t*)impl;
	if (!h || !h->pt) {
		return PANUTIERRNO_PLAINERR;
	}

	pardet_rescan();
	point_fire(h->pt);
	return PANUTIERRNO_PLAINSUCCESS;
}

static const handle_ops_t pardetr_ops = {
	.open = pardetr_open,
	.activate = pardetr_activate,
	.ready = pardetr_ready,
	.waitq = pardetr_waitq,
	.close = pardetr_close,
};

void pardet_init(void) {
	point_init(&pardetr_point, true, false);
	if (registry_add("/dvc/pardetr", INODE_POINT, &pardetr_point, &pardetr_ops) != 0) {
		klog(KLOG_WARN, "pardet: failed to register /dvc/pardetr\n");
	}
}
