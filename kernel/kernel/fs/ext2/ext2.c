/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "kernel/block/block.h"
#include <kernel/fs/ext2.h>
#include <kernel/handle/registry.h>
#include <panuti/errno.h>
#include <kernel/memman/slab.h>
#include <kernel/block/utils.h>
#include <kernel/wallclock.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>
#include "helpers.h"

#define EXT2_MAGIC 0xEF53

#define EXT2_INCOMPAT_FILETYPE 0x0002
#define EXT2_INCOMPAT_SUPPORTED (EXT2_INCOMPAT_FILETYPE)

#define EXT2_RO_COMPAT_SPARSE_SUPER 0x0001
#define EXT2_RO_COMPAT_LARGE_FILE 0x0002
#define EXT2_RO_COMPAT_SUPPORTED (EXT2_RO_COMPAT_SPARSE_SUPER | EXT2_RO_COMPAT_LARGE_FILE)

#define EXT2_STATE_MOUNTED 0
#define EXT2_STATE_CLEAN 1

#define EXT2_WRITES_IMPLEMENTED 1

#define EXT2_MAX_INODE_SIZE 256

static uint32_t ext2_now(void) {
	int64_t cs = walltime_cs();

	if (cs <= 0) {
		return 0;
	}

	uint64_t secs = (uint64_t)cs / 100u;

	return secs > UINT32_MAX ? UINT32_MAX : (uint32_t)secs;
}

static void ext2_stamp(ext2_inode_hdr_t* hdr, bool atime, bool mtime, bool ctime) {
	uint32_t now = ext2_now();

	if (atime) {
		hdr->atime = now;
	}

	if (mtime) {
		hdr->mtime = now;
	}

	if (ctime) {
		hdr->ctime = now;
	}
}

static void ext2_touch_atime(ext2_t* fs, uint32_t inum, ext2_inode_hdr_t* hdr) {
	if (fs->read_only) {
		return;
	}

	uint32_t now = ext2_now();

	if (hdr->atime == now) {
		return;
	}

	hdr->atime = now;
	ext2_write_inode(fs, inum, hdr);
}

static int ext2_sync(void* fs_impl) {
	ext2_t* fs = fs_impl;

	if (!fs || !fs->block_device || !fs->superblock) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_PLAINSUCCESS;
	}

	if (ext2_pending_free_flush(fs) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	if (ext2_sync_metadata(fs) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	if (block_flush(fs->block_device) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	return PANUTIERRNO_PLAINSUCCESS;
}

static int ext2_sync_result(ext2_t* fs, int rc) {
	if (rc != 0) {
		return rc;
	}

	return ext2_sync(fs);
}

static int ext2_validate_gdt(ext2_t* fs) {
    uint32_t itables_in_group = div_ceil_u32(fs->inode_size * fs->superblock->inodes_per_group, fs->block_size);

    for (uint32_t i = 0; i < fs->group_count; i++) {
        const ext2_group_desc_t* gd = &fs->gdt[i];

        if (gd->block_bitmap >= fs->superblock->blocks_count ||
            gd->inode_bitmap >= fs->superblock->blocks_count) {
            return -1;
        }

        if (gd->inode_table >= fs->superblock->blocks_count) {
            return -1;
        }

        // the inode table of the last group runs to the end of the volume
        if ((uint64_t)gd->inode_table + itables_in_group > fs->superblock->blocks_count) {
            return -1;
        }
    }

    return 0;
}

static inode_t* ext2_lookup(void* fs_impl, inode_t* dir, const char* name, size_t len) {
	ext2_t* fs = fs_impl;

	if (!fs || !dir || !name || len == 0 || len > EXT2_NAME_LEN) {
		return nullptr;
	}

	if (dir->type != INODE_DIR) {
		return nullptr;
	}

	// inode_t has nowhere to record the on-disk inode number, so it can only
	// come from the per-inode state mount and lookup hang off impl
	ext2_inode_t* dir_inode = dir->impl;

	if (!dir_inode || dir_inode->fs != fs) {
		return nullptr;
	}

	// walk() resolves through the mount rather than through the dirent list, so
	// this is the only thing that stops a repeated lookup of the same name from
	// allocating another inode every time
	dirent_t* cached = registry_finddirent(dir, name, len);

	if (cached) {
		return cached->inode;
	}

	ext2_inode_hdr_t dih;

	if (ext2_read_inode(fs, dir_inode->inum, &dih) != 0) {
		return nullptr;
	}

	if ((dih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return nullptr;
	}

	// looking a name up reads the directory, so its access time moves forward
	ext2_touch_atime(fs, dir_inode->inum, &dih);

	if (dih.size == 0) {
		return nullptr; // mke2fs gives a fresh empty directory no blocks at all
	}

	// a directory cannot be larger than the volume holding it. bounding it here
	// keeps a corrupt size from turning into a very long scan
	if ((uint64_t)dih.size > (uint64_t)fs->superblock->blocks_count * fs->block_size) {
		return nullptr;
	}

	uint8_t* data = kmalloc(fs->block_size, 1);

	if (!data) {
		return nullptr;
	}

	uint32_t nblocks = div_ceil_u32(dih.size, fs->block_size);
	uint32_t inum = 0;

	// i_block lives at offset 40 of a packed record, so it is not guaranteed to
	// be aligned. copying it out gives the block mapper a properly aligned array
	uint32_t i_block[15];

	memcpy(i_block, dih.block, sizeof(i_block));

	for (uint32_t bi = 0; bi < nblocks && inum == 0; bi++) {
		uint32_t phys;

		if (ext2_map_block(fs, i_block, bi, &phys) != 0) {
			continue; // sparse or corrupt, a later block may still be readable
		}

		if (ext2_read_block(fs, phys, data) != BLOCK_OK) {
			continue;
		}

		uint32_t off = 0;
		uint32_t hdr_len = ext2_dirent_hdr_len(fs);

		while (off < fs->block_size) {
			ext2_dirent_hdr_t d;

			if (ext2_dirent_at(fs, data, off, &d) != 1) {
				break;
			}

			if (d.inode == 0) {
				off += d.rec_len;
				continue; // deleted entry
			}

			if (d.name_len == 0 ||
				d.name_len > d.rec_len - hdr_len) {
				break;
			}

			if (d.name_len == len &&
				memcmp(data + off + hdr_len, name, len) == 0) {
				inum = d.inode;
				break;
			}

			off += d.rec_len;
		}
	}

	kfree(data);

	if (inum == 0) {
		return nullptr;
	}

	// mode is the authority on the type. without the FILETYPE feature byte 7 of
	// the record is not a type at all, and even with it the value is only a hint,
	// so trusting it would stick, because this inode is cached for the whole mount
	ext2_inode_hdr_t child;

	if (ext2_read_inode(fs, inum, &child) != 0 || child.dtime != 0) {
		return nullptr;
	}

	inode_type_t type;
	uint16_t fmt = child.mode & EXT2_S_IFMT;

	if (fmt == EXT2_S_IFDIR) {
		type = INODE_DIR;
	} else if (fmt == EXT2_S_IFREG) {
		type = INODE_FILE;
	} else {
		// inode_type_t has no link or device type, and reporting one as a
		// plain file would only produce a nonsense read later
		return nullptr;
	}

	inode_t* n = registry_inode_alloc(type);

	if (!n) {
		return nullptr;
	}

	ext2_inode_t* impl = kmalloc(sizeof(ext2_inode_t), alignof(ext2_inode_t));

	if (!impl) {
		inode_unref(n);
		return nullptr;
	}

	impl->fs = fs;
	impl->inum = inum;
	n->impl = impl;

	if (!registry_linkdirent(dir, name, len, n)) {
		n->impl = nullptr;
		kfree(impl);
		inode_unref(n);
		return nullptr;
	}

	impl->next = fs->inode_list;
	fs->inode_list = impl;

	// hand back the reference registry_inode_alloc started with. the dirent
	// holds the only remaining one, and drops it on unlink or at unmount
	inode_unref(n);

	return n;
}

static int ext2_create(void* fs_impl, inode_t* dir, const char* name, size_t len, inode_type_t type) {
	ext2_t* fs = fs_impl;
	ext2_inode_hdr_t dih;
	uint32_t inum = 0;

	if (!fs || !dir || !name) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	if (!ext2_dirent_name_ok(name, len)) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (type != INODE_DIR && type != INODE_FILE) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	ext2_inode_t* di = dir->impl;

	if (!di || di->fs != fs) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (ext2_read_inode(fs, di->inum, &dih) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((dih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (ext2_dirent_find(fs, &dih, name, len, &inum) == 0) {
		return PANUTIERRNO_EXISTS;
	}

	if (ext2_alloc_inode(fs, &inum) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	ext2_inode_hdr_t tgt;

	memset(&tgt, 0, sizeof(tgt));
	tgt.links_count = 1;
	tgt.size = 0;
	tgt.blocks = 0;
	ext2_stamp(&tgt, true, true, true);

	uint8_t file_type = (type == INODE_DIR) ? EXT2_FT_DIR : EXT2_FT_REG;

	if (type == INODE_DIR) {
		tgt.mode = EXT2_S_IFDIR | 0755;

		tgt.links_count = 2;
	} else {
		tgt.mode = EXT2_S_IFREG | 0644;
	}

	if (ext2_write_inode(fs, inum, &tgt) != BLOCK_OK) {
		ext2_free_inode(fs, inum);

		return PANUTIERRNO_PLAINERR;
	}

	if (type == INODE_DIR && ext2_dirs_count_adjust(fs, inum, 1) != 0) {
		ext2_inode_retire(fs, inum);
		ext2_free_inode(fs, inum);

		return PANUTIERRNO_PLAINERR;
	}

	if (type == INODE_DIR) {
		uint32_t phys = 0;

		if (ext2_alloc_block(fs, &phys) != 0) {
			ext2_inode_retire(fs, inum);
			ext2_free_inode(fs, inum);

			return PANUTIERRNO_PLAINERR;
		}

		uint8_t* buf = kmalloc(fs->block_size, fs->block_size);

		if (!buf) {
			ext2_free_block(fs, phys);
			ext2_inode_retire(fs, inum);
			ext2_free_inode(fs, inum);

			return PANUTIERRNO_PLAINERR;
		}

		int built = ext2_dirent_init_dir(fs, buf, inum, di->inum);

		if (built != 0 || ext2_write_block(fs, phys, buf) != BLOCK_OK) {
			kfree(buf);
			ext2_free_block(fs, phys);
			ext2_inode_retire(fs, inum);
			ext2_free_inode(fs, inum);

			return PANUTIERRNO_PLAINERR;
		}

		kfree(buf);

		// a recycled inode number may still be the readdir cache's key from
		// the directory that used to live here; this block is its content now
		if (fs->cached_dir_inode == inum) {
			fs->cached_dir_inode = 0;
		}

		tgt.block[0] = phys;
		tgt.size = fs->block_size;
		tgt.blocks = ext2_sectors_per_block(fs);

		if (ext2_write_inode(fs, inum, &tgt) != BLOCK_OK) {
			ext2_free_block(fs, phys);
			ext2_inode_retire(fs, inum);
			ext2_free_inode(fs, inum);

			return PANUTIERRNO_PLAINERR;
		}
	}

	ext2_stamp(&dih, false, true, true);

	int added = ext2_dirent_add(fs, &dih, di->inum, inum, name, len, file_type);

	if (added == 0) {
		if (type == INODE_DIR) {
			dih.links_count++;
		}

		if (ext2_write_inode(fs, di->inum, &dih) != BLOCK_OK) {
			ext2_dirent_remove(fs, &dih, name, len);
			ext2_inode_retire(fs, inum);
			ext2_free_inode(fs, inum);

			return PANUTIERRNO_PLAINERR;
		}
	}

	if (added == EXT2_DIRENT_EXISTS) {
		ext2_inode_retire(fs, inum);
		ext2_free_inode(fs, inum);

		return PANUTIERRNO_EXISTS;
	}

	if (added != 0) {
		ext2_inode_retire(fs, inum);
		ext2_free_inode(fs, inum);

		return PANUTIERRNO_PLAINERR;
	}

	return ext2_sync_result(fs, 0);
}

static int ext2_unlink(void* fs_impl, inode_t* dir, const char* name, size_t len) {
	ext2_t* fs = fs_impl;
	
	// dih 💔
	ext2_inode_hdr_t dih;
	
	ext2_inode_hdr_t tgt;
	uint32_t inum = 0;

	if (!fs || !dir || !name) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	if (!ext2_dirent_name_ok(name, len)) {
		return PANUTIERRNO_INVALIDARG;
	}

	ext2_inode_t* di = dir->impl;

	if (!di || di->fs != fs) {
		return PANUTIERRNO_INVALIDARG;
	}

	// "." and ".." are how the tree stays connected.
	if ((len == 1 && name[0] == '.') ||
		(len == 2 && name[0] == '.' && name[1] == '.')) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	if (ext2_read_inode(fs, di->inum, &dih) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((dih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (ext2_dirent_find(fs, &dih, name, len, &inum) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (ext2_read_inode(fs, inum, &tgt) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	uint32_t now = ext2_now();

	if (tgt.dtime != 0) {
		if (ext2_dirent_remove(fs, &dih, name, len) != 0) {
			return PANUTIERRNO_PLAINERR;
		}

		ext2_stamp(&dih, false, true, true);

		if (ext2_write_inode(fs, di->inum, &dih) != BLOCK_OK) {
			return PANUTIERRNO_PLAINERR;
		}

		return ext2_sync_result(fs, 0);
	}

	if ((tgt.mode & EXT2_S_IFMT) == EXT2_S_IFDIR) {
		bool empty = false;

		if (ext2_dirent_is_empty(fs, &tgt, &empty) != 0) {
			return PANUTIERRNO_PLAINERR;
		}

		if (!empty) {
			return PANUTIERRNO_BUSY;
		}
	}

	if (ext2_dirent_remove(fs, &dih, name, len) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	bool is_dir = (tgt.mode & EXT2_S_IFMT) == EXT2_S_IFDIR;
	uint32_t drop = is_dir ? 2 : 1;

	if (is_dir) {
		if (dih.links_count <= 1) {
			ext2_dirent_add(fs, &dih, di->inum, inum, name, len, EXT2_FT_DIR);

			return PANUTIERRNO_PLAINERR;
		}

		dih.links_count--;
	}

	ext2_stamp(&dih, false, true, true);

	if (tgt.links_count > drop) {
		uint16_t orig_links = tgt.links_count;
		uint32_t orig_ctime = tgt.ctime;

		tgt.links_count -= drop;
		tgt.ctime = now;

		if (ext2_write_inode(fs, inum, &tgt) != BLOCK_OK) {
			if (is_dir) {
				dih.links_count++;
			}

			ext2_dirent_add(fs, &dih, di->inum, inum, name, len,
				is_dir ? EXT2_FT_DIR : EXT2_FT_REG);

			return PANUTIERRNO_PLAINERR;
		}

		if (ext2_write_inode(fs, di->inum, &dih) != BLOCK_OK) {
			tgt.links_count = orig_links;
			tgt.ctime = orig_ctime;
			ext2_write_inode(fs, inum, &tgt);

			if (is_dir) {
				dih.links_count++;
			}

			ext2_dirent_add(fs, &dih, di->inum, inum, name, len,
				is_dir ? EXT2_FT_DIR : EXT2_FT_REG);

			return PANUTIERRNO_PLAINERR;
		}

		return ext2_sync_result(fs, 0);
	}

	if (ext2_inode_retire(fs, inum) == 0) {
		if (ext2_write_inode(fs, di->inum, &dih) == BLOCK_OK) {
			return ext2_sync_result(fs, 0);
		}

		return PANUTIERRNO_PLAINERR;
	}

	if (is_dir) {
		dih.links_count++;
	}

	if (ext2_dirent_add(fs, &dih, di->inum, inum, name, len,
		is_dir ? EXT2_FT_DIR : EXT2_FT_REG) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	if (is_dir && ext2_write_inode(fs, di->inum, &dih) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	return PANUTIERRNO_PLAINERR;
}

static bool ext2_in_subtree(ext2_t* fs, uint32_t root_inum, uint32_t start_inum) {
	if (root_inum == start_inum) {
		return true;
	}

	uint32_t cur = start_inum;

	for (uint32_t hops = 0; hops <= fs->superblock->inodes_count; hops++) {
		if (cur == EXT2_ROOT_INO || cur == 0) {
			return false;
		}

		ext2_inode_hdr_t h;

		if (ext2_read_inode(fs, cur, &h) != 0 || (h.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
			return false;
		}

		uint32_t up = 0;

		if (ext2_dirent_find(fs, &h, "..", 2, &up) != 0 || up == cur) {
			return false;
		}

		cur = up;

		if (cur == root_inum) {
			return true;
		}
	}

	return false;
}

static int ext2_rename(void* fs_impl, inode_t* old_dir, const char* old_name, size_t old_len,
                       inode_t* new_dir, const char* new_name, size_t new_len) {
	ext2_t* fs = fs_impl;
	ext2_inode_hdr_t odih;
	ext2_inode_hdr_t ndih;
	ext2_inode_hdr_t tgt;
	uint32_t inum = 0;
	uint32_t existing = 0;

	if (!fs || !old_dir || !new_dir || !old_name || !new_name) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	if (!ext2_dirent_name_ok(old_name, old_len) || !ext2_dirent_name_ok(new_name, new_len)) {
		return PANUTIERRNO_INVALIDARG;
	}

	if ((old_len == 1 && old_name[0] == '.') ||
		(old_len == 2 && old_name[0] == '.' && old_name[1] == '.') ||
		(new_len == 1 && new_name[0] == '.') ||
		(new_len == 2 && new_name[0] == '.' && new_name[1] == '.')) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	ext2_inode_t* odi = old_dir->impl;
	ext2_inode_t* ndi = new_dir->impl;

	if (!odi || odi->fs != fs || !ndi || ndi->fs != fs) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (ext2_read_inode(fs, odi->inum, &odih) != 0 || ext2_read_inode(fs, ndi->inum, &ndih) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((odih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR ||
		(ndih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (odi->inum == ndi->inum && old_len == new_len &&
		memcmp(old_name, new_name, old_len) == 0) {
		return 0;
	}

	if (ext2_dirent_find(fs, &odih, old_name, old_len, &inum) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (ext2_read_inode(fs, inum, &tgt) != 0 || tgt.dtime != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	bool is_dir = (tgt.mode & EXT2_S_IFMT) == EXT2_S_IFDIR;
	bool crosses = odi->inum != ndi->inum;
	uint32_t now = ext2_now();

	tgt.ctime = now;

	if (is_dir && crosses && ext2_in_subtree(fs, inum, ndi->inum)) {
		return PANUTIERRNO_BUSY;
	}

	if (ext2_dirent_find(fs, &ndih, new_name, new_len, &existing) == 0) {
		if (existing == inum) {
			return 0;
		}

		ext2_inode_hdr_t dst;

		if (ext2_read_inode(fs, existing, &dst) != 0 || dst.dtime != 0) {
			return PANUTIERRNO_NOTFOUND;
		}

		bool dst_is_dir = (dst.mode & EXT2_S_IFMT) == EXT2_S_IFDIR;

		if (is_dir != dst_is_dir) {
			return PANUTIERRNO_UNSUPPORTEDOP;
		}

		if (dst_is_dir) {
			bool empty = false;

			if (ext2_dirent_is_empty(fs, &dst, &empty) != 0) {
				return PANUTIERRNO_PLAINERR;
			}

			if (!empty) {
				return PANUTIERRNO_BUSY;
			}
		}

		int rep = ext2_unlink(fs, new_dir, new_name, new_len);

		if (rep != 0) {
			return rep;
		}

		if (ext2_read_inode(fs, ndi->inum, &ndih) != 0) {
			return PANUTIERRNO_NOTFOUND;
		}
	}

	uint8_t file_type = is_dir ? EXT2_FT_DIR : EXT2_FT_REG;

	ext2_stamp(&ndih, false, true, true);

	int added = ext2_dirent_add(fs, &ndih, ndi->inum, inum, new_name, new_len, file_type);

	if (added == EXT2_DIRENT_EXISTS) {
		return PANUTIERRNO_EXISTS;
	}

	if (added != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	if (is_dir && crosses) {
		if (ext2_dirent_set_parent(fs, &tgt, ndi->inum) != 0) {
			ext2_dirent_remove(fs, &ndih, new_name, new_len);

			return PANUTIERRNO_PLAINERR;
		}

		if (odih.links_count > 1) {
			odih.links_count--;
		}

		ndih.links_count++;
	}

	bool wrote_parents = false;

	if (is_dir && crosses) {
		ext2_stamp(&odih, false, true, true);
		ext2_stamp(&ndih, false, true, true);

		bool old_ok = ext2_write_inode(fs, odi->inum, &odih) == BLOCK_OK;
		bool new_ok = ext2_write_inode(fs, ndi->inum, &ndih) == BLOCK_OK;

		wrote_parents = old_ok && new_ok;

		if (!wrote_parents) {
			if (old_ok) {
				odih.links_count++;
				ext2_write_inode(fs, odi->inum, &odih);
			}

			if (new_ok) {
				ndih.links_count--;
				ext2_write_inode(fs, ndi->inum, &ndih);
			}

			ext2_dirent_set_parent(fs, &tgt, odi->inum);
			ext2_dirent_remove(fs, &ndih, new_name, new_len);

			return PANUTIERRNO_PLAINERR;
		}
	}

	if (ext2_dirent_remove(fs, &odih, old_name, old_len) != 0) {
		ext2_dirent_remove(fs, &ndih, new_name, new_len);

		if (is_dir && crosses) {
			if (wrote_parents) {
				odih.links_count++;
				ndih.links_count--;
				ext2_write_inode(fs, odi->inum, &odih);
				ext2_write_inode(fs, ndi->inum, &ndih);
			}

			ext2_dirent_set_parent(fs, &tgt, odi->inum);
		}

		return PANUTIERRNO_PLAINERR;
	}

	if (!wrote_parents) {
		ext2_stamp(&odih, false, true, true);
		ext2_stamp(&ndih, false, true, true);

		if (odi->inum == ndi->inum) {
			if (ext2_write_inode(fs, ndi->inum, &ndih) != BLOCK_OK) {
				return PANUTIERRNO_PLAINERR;
			}
		} else {
			if (ext2_write_inode(fs, odi->inum, &odih) != BLOCK_OK ||
				ext2_write_inode(fs, ndi->inum, &ndih) != BLOCK_OK) {
				return PANUTIERRNO_PLAINERR;
			}
		}
	}

	if (ext2_write_inode(fs, inum, &tgt) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	return ext2_sync_result(fs, 0);
}

static int ext2_link(void* fs_impl, inode_t* target, inode_t* dir,
                     const char* name, size_t len) {
	ext2_t* fs = fs_impl;
	ext2_inode_hdr_t dih;
	ext2_inode_hdr_t tgt;
	uint32_t inum;

	if (!fs || !target || !dir || !name) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	if (!ext2_dirent_name_ok(name, len)) {
		return PANUTIERRNO_INVALIDARG;
	}

	ext2_inode_t* ti = target->impl;
	ext2_inode_t* di = dir->impl;

	if (!ti || !di || ti->fs != fs || di->fs != fs) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	if (target->type != INODE_FILE) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	inum = ti->inum;

	if (inum == 0 || inum == di->inum) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (ext2_read_inode(fs, inum, &tgt) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (tgt.dtime != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((tgt.mode & EXT2_S_IFMT) != EXT2_S_IFREG) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	if (ext2_read_inode(fs, di->inum, &dih) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((dih.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return PANUTIERRNO_NOTFOUND;
	}

	uint32_t now = ext2_now();

	ext2_stamp(&dih, false, true, true);

	int added = ext2_dirent_add(fs, &dih, di->inum, inum, name, len, EXT2_FT_REG);
	if (added == EXT2_DIRENT_EXISTS) {
		return PANUTIERRNO_EXISTS;
	}

	if (added != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	if (tgt.links_count == UINT16_MAX) {
		ext2_dirent_remove(fs, &dih, name, len);
		return PANUTIERRNO_BUSY;
	}

	tgt.links_count++;
	tgt.ctime = now;

	if (ext2_write_inode(fs, inum, &tgt) == BLOCK_OK) {
		if (ext2_write_inode(fs, di->inum, &dih) == BLOCK_OK) {
			return ext2_sync_result(fs, 0);
		}

		tgt.links_count--;
		ext2_write_inode(fs, inum, &tgt);
		ext2_dirent_remove(fs, &dih, name, len);

		return PANUTIERRNO_PLAINERR;
	}

	ext2_dirent_remove(fs, &dih, name, len);

	return PANUTIERRNO_PLAINERR;
}

static int ext2_inode_length(ext2_t* fs, const ext2_inode_hdr_t* hdr, uint64_t* out) {
	uint64_t len = ext2_inode_size(fs, hdr);

	if (len > (uint64_t)fs->superblock->blocks_count * fs->block_size) {
		return -1; // zero is a real length, so it cannot double as the failure mark
	}

	*out = len;
	return 0;
}

static int ext2_time_from_centis(time_t centis, uint32_t* out) {
	if (centis < 0) {
		return PANUTIERRNO_INVALIDARG;
	}

	int64_t seconds = (int64_t)(centis / 100);

	if (seconds > UINT32_MAX) {
		return PANUTIERRNO_INVALIDARG;
	}

	*out = (uint32_t)seconds;
	return 0;
}

static int ext2_inode_resize(ext2_t* fs, ext2_inode_hdr_t* hdr, uint64_t new_size) {
	if (new_size > (uint64_t)fs->superblock->blocks_count * fs->block_size) {
		return PANUTIERRNO_INVALIDARG; // past the end of the volume
	}

	if (!fs->large_files && new_size > 0xFFFFFFFFu) {
		return PANUTIERRNO_INVALIDARG;
	}

	uint64_t cur_size = 0;

	if (ext2_inode_length(fs, hdr, &cur_size) != 0) {
		return PANUTIERRNO_PLAINERR;
	}

	if (new_size < cur_size) {
		uint32_t first = (uint32_t)((new_size + fs->block_size - 1) / fs->block_size);
		uint32_t last = (uint32_t)((cur_size + fs->block_size - 1) / fs->block_size);

		if (last > 0) {
			last--;
		}

		uint32_t freed = 0;

		if (ext2_free_blocks_from(fs, hdr, first, last, &freed) != 0) {
			return PANUTIERRNO_PLAINERR;
		}

		uint32_t drop = freed * ext2_sectors_per_block(fs);

		hdr->blocks = drop > hdr->blocks ? 0 : hdr->blocks - drop;
	}

	hdr->size = (uint32_t)new_size;
	hdr->size_high = fs->large_files ? (uint32_t)(new_size >> 32) : 0;

	return 0;
}

static int ext2_getattr(void* fs_impl, inode_t* node, struct inode_attr* attr) {
	ext2_t* fs = fs_impl;

	if (!fs || !node || !attr) {
		return PANUTIERRNO_INVALIDARG;
	}

	ext2_inode_t* ii = node->impl;
	if (!ii || ii->fs != fs) {
		return PANUTIERRNO_NOTFOUND;
	}

	ext2_inode_hdr_t hdr;
	if (ext2_read_inode(fs, ii->inum, &hdr) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (hdr.dtime != 0) {
		return PANUTIERRNO_NOTFOUND; // unlinked: the name is gone, so there is nothing to report
	}

	uint64_t len = 0;
	if (ext2_inode_length(fs, &hdr, &len) != 0) {
		return PANUTIERRNO_PLAINERR; // an impossible length is a length we cannot vouch for
	}

	*attr = (inode_attr_t){
		.valid = INODE_ATTR_SIZE | INODE_ATTR_ATIME | INODE_ATTR_MTIME | INODE_ATTR_CTIME,
		.size = (int64_t)len,
		.atime = (time_t)hdr.atime * 100,
		.mtime = (time_t)hdr.mtime * 100,
		.ctime = (time_t)hdr.ctime * 100,
	};

	return 0;
}

static int ext2_setattr(void* fs_impl, inode_t* node, const struct inode_attr* attr, uint32_t mask) {
	ext2_t* fs = fs_impl;

	if (!fs || !node || !attr) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (mask & ~INODE_ATTR_ALL) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (mask & INODE_ATTR_BTIME) {
		return PANUTIERRNO_UNSUPPORTEDOP;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	ext2_inode_t* ii = node->impl;
	if (!ii || ii->fs != fs) {
		return PANUTIERRNO_NOTFOUND;
	}

	ext2_inode_hdr_t hdr;
	if (ext2_read_inode(fs, ii->inum, &hdr) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if (hdr.dtime != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	uint32_t atime = hdr.atime;
	uint32_t mtime = hdr.mtime;
	uint32_t ctime = hdr.ctime;

	if (mask & INODE_ATTR_ATIME) {
		int rc = ext2_time_from_centis(attr->atime, &atime);
		if (rc != 0) {
			return rc;
		}
	}

	if (mask & INODE_ATTR_MTIME) {
		int rc = ext2_time_from_centis(attr->mtime, &mtime);
		if (rc != 0) {
			return rc;
		}
	}

	if (mask & INODE_ATTR_CTIME) {
		int rc = ext2_time_from_centis(attr->ctime, &ctime);
		if (rc != 0) {
			return rc;
		}
	}

	bool size_changed = false;

	if (mask & INODE_ATTR_SIZE) {
		if ((hdr.mode & EXT2_S_IFMT) != EXT2_S_IFREG) {
			return PANUTIERRNO_UNSUPPORTEDOP;
		}

		if (attr->size < 0) {
			return PANUTIERRNO_INVALIDARG;
		}

		uint64_t old_size = 0;

		if (ext2_inode_length(fs, &hdr, &old_size) != 0) {
			return PANUTIERRNO_PLAINERR;
		}

		size_changed = (uint64_t)attr->size != old_size;

		int rc = ext2_inode_resize(fs, &hdr, (uint64_t)attr->size);
		if (rc != 0) {
			return rc;
		}
	}

	uint32_t now = ext2_now();

	if (size_changed && !(mask & INODE_ATTR_MTIME)) {
		mtime = now;
	}

	if ((mask & (INODE_ATTR_ATIME | INODE_ATTR_MTIME | INODE_ATTR_SIZE)) &&
		!(mask & INODE_ATTR_CTIME)) {
		ctime = now;
	}

	hdr.atime = atime;
	hdr.mtime = mtime;
	hdr.ctime = ctime;

	if (ext2_write_inode(fs, ii->inum, &hdr) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	return ext2_sync_result(fs, 0);
}

static void* ext2_open(void* fs_impl, inode_t* node) {
	ext2_t* fs = fs_impl;

	if (!fs || !node) {
		return nullptr;
	}

	ext2_inode_t* ii = node->impl;
	if (!ii || ii->fs != fs) {
		return nullptr;
	}

	ext2_inode_hdr_t hdr;
	if (ext2_read_inode(fs, ii->inum, &hdr) != 0) {
		return nullptr;
	}

	if (hdr.dtime != 0) {
		return nullptr; // unlinked since the name was resolved
	}

	// trust the inode, not the name we were handed: a directory or a symlink is
	// not a file, and opening one as a file would hand out a nonsense handle.
	// this is the same rule readdir applies when classifying entries.
	if ((hdr.mode & EXT2_S_IFMT) != EXT2_S_IFREG) {
		return nullptr;
	}

	// refuse a length that does not fit on the volume, so read is never asked to
	// walk a corrupt size across millions of blocks that hold nothing
	uint64_t len = 0;
	if (ext2_inode_length(fs, &hdr, &len) != 0) {
		return nullptr;
	}

	ext2_file_t* f = kmalloc(sizeof(ext2_file_t), alignof(ext2_file_t));
	if (!f) {
		return nullptr;
	}

	f->fs = fs;
	f->inum = ii->inum;
	f->size = len;
	memcpy(f->block, hdr.block, sizeof(f->block));

	return f;
}

static int ext2_read_part(ext2_t* fs, uint32_t block, uint32_t within, void* buf, size_t len) {
	if (len == 0) {
		return BLOCK_OK;
	}

	if (block >= fs->superblock->blocks_count) {
		return BLOCK_ERR_INVAL;
	}

	uint64_t offset = (uint64_t)block * fs->block_size + within;
	if (offset > UINT64_MAX - len) {
		return BLOCK_ERR_INVAL;
	}

	return block_read_bytes(fs->block_device, offset, len, buf);
}

static int ext2_read(void* file_impl, void* buf, size_t len, size_t offset) {
	if (!file_impl || !buf) {
		return -1;
	}

	ext2_file_t* f = file_impl;
	ext2_t* fs = f->fs;

	if (!fs || !fs->block_device || !fs->superblock) {
		return -1;
	}

	if (len > (size_t)INT_MAX) {
		len = (size_t)INT_MAX;
	}

	ext2_inode_hdr_t hdr;

	if (ext2_read_inode(fs, f->inum, &hdr) != 0) {
		return -1;
	}

	uint64_t on_disk = 0;

	if (ext2_inode_length(fs, &hdr, &on_disk) != 0) {
		return -1;
	}

	f->size = on_disk;
	memcpy(f->block, hdr.block, sizeof(f->block));

	if ((uint64_t)offset >= f->size) {
		ext2_touch_atime(fs, f->inum, &hdr);
		return 0;
	}

	uint64_t avail = f->size - (uint64_t)offset;
	if ((uint64_t)len > avail) {
		len = (size_t)avail;
	}

	uint64_t pos = (uint64_t)offset;
	size_t done = 0;

	while (done < len) {
		uint32_t index = (uint32_t)(pos / fs->block_size);
		uint32_t within = (uint32_t)(pos % fs->block_size);

		size_t chunk = fs->block_size - within;
		if (chunk > len - done) {
			chunk = len - done;
		}

		uint8_t* dst = (uint8_t*)buf + done;
		uint32_t phys = 0;

		if (ext2_map_block(fs, f->block, index, &phys) == 0) {
			if (within == 0 && chunk == fs->block_size && (len - done) > fs->block_size) {
				uint32_t run_blocks = 1;
				uint32_t prev_phys = phys;
				size_t remaining = len - done - chunk;
				uint32_t next_index = index + 1;

				while (remaining >= fs->block_size) {
					uint32_t next_phys = 0;

					if (ext2_map_block(fs, f->block, next_index, &next_phys) != 0) {
						break;
					}

					if (next_phys != prev_phys + 1) {
						break;
					}

					run_blocks++;
					prev_phys = next_phys;
					next_index++;
					chunk += fs->block_size;
					remaining -= fs->block_size;
				}

				if (ext2_read_part(fs, phys, 0, dst, run_blocks * (size_t)fs->block_size) != BLOCK_OK) {
					return -1;
				}
			} else {
				if (ext2_read_part(fs, phys, within, dst, chunk) != BLOCK_OK) {
					return -1;
				}
			}
		} else {
			memset(dst, 0, chunk);
		}

		done += chunk;
		pos += chunk;
	}

	ext2_touch_atime(fs, f->inum, &hdr);

	return (int)done;
}

static int ext2_write(void* file_impl, const void* buf, size_t len, size_t offset) {
	if (!file_impl || (!buf && len != 0)) {
		return -1;
	}

	ext2_file_t* f = file_impl;
	ext2_t* fs = f->fs;

	if (!fs || !fs->block_device || !fs->superblock) {
		return -1;
	}

	// a mount that came up read-only must never reach the disk, no matter what
	// the caller asks for. the fs layer does not police this for us.
	if (fs->read_only) {
		return -1;
	}

	if (len == 0) {
		return 0;
	}

	if (len > (size_t)INT_MAX) {
		len = (size_t)INT_MAX;
	}

	uint64_t end = (uint64_t)offset + (uint64_t)len;

	if (end < (uint64_t)offset) {
		return -1; // wrapped
	}

	if (end > (uint64_t)fs->superblock->blocks_count * fs->block_size) {
		return -1; // past the end of the volume
	}

	ext2_inode_hdr_t hdr;

	if (ext2_read_inode(fs, f->inum, &hdr) != 0) {
		return -1;
	}

	uint32_t spb = ext2_sectors_per_block(fs);

	uint64_t disk_size = 0;

	if (ext2_inode_length(fs, &hdr, &disk_size) != 0) {
		return -1;
	}

	uint64_t orig_size = disk_size;
	uint32_t orig_mtime = hdr.mtime;
	uint32_t orig_ctime = hdr.ctime;
	uint32_t now = ext2_now();
	bool wrote_meta = false;

	f->size = disk_size;
	memcpy(f->block, hdr.block, sizeof(f->block));

	uint32_t i_block[15];

	memcpy(i_block, hdr.block, sizeof(i_block));

	uint32_t* claimed = NULL;
	uint32_t claimed_count = 0;
	uint32_t claimed_cap = 0;
	int grew_blocks = 0;
	int rc_ret = -1;

	for (uint64_t p = (uint64_t)offset; p < end; ) {
		uint32_t index = (uint32_t)(p / fs->block_size);
		uint32_t within = (uint32_t)(p % fs->block_size);

		size_t chunk = fs->block_size - within;
		if ((uint64_t)chunk > end - p) {
			chunk = (size_t)(end - p);
		}

		uint32_t phys = 0;

		if (ext2_map_block(fs, i_block, index, &phys) != 0 || phys == 0) {
			if (ext2_map_block_alloc(fs, &hdr, index, &phys) != 0) {
				goto out;
			}

			memcpy(i_block, hdr.block, sizeof(i_block));

			if (claimed_count == claimed_cap) {
				uint32_t cap = claimed_cap ? claimed_cap * 2 : 8;
				uint32_t* bigger = kmalloc(cap * sizeof(uint32_t), sizeof(uint32_t));

				if (!bigger) {
					goto out;
				}

				if (claimed_count) {
					memcpy(bigger, claimed, claimed_count * sizeof(uint32_t));
				}

				kfree(claimed);
				claimed = bigger;
				claimed_cap = cap;
			}

			claimed[claimed_count++] = index;
			grew_blocks = 1;
		}

		p += chunk;
	}

	// ownership must be durable before any data lands in those blocks
	if (grew_blocks || end > f->size) {
		if (end > f->size) {
			if (!fs->large_files && end > 0xFFFFFFFFu) {
				goto out;
			}

			hdr.size = (uint32_t)end;
			hdr.size_high = fs->large_files ? (uint32_t)(end >> 32) : 0;
		}

		hdr.mtime = now;
		hdr.ctime = now;

		if (ext2_write_inode(fs, f->inum, &hdr) != BLOCK_OK) {
			goto out;
		}

		wrote_meta = true;
	}

	size_t done = 0;
	uint64_t pos = (uint64_t)offset;

	while (done < len) {
		uint32_t index = (uint32_t)(pos / fs->block_size);
		uint32_t within = (uint32_t)(pos % fs->block_size);

		size_t chunk = fs->block_size - within;
		if (chunk > len - done) {
			chunk = len - done;
		}

		uint32_t phys = 0;

		memcpy(i_block, hdr.block, sizeof(i_block));

		if (ext2_map_block(fs, i_block, index, &phys) != 0 || phys == 0) {
			goto out;
		}

		uint64_t base = (uint64_t)phys * fs->block_size;
		const uint8_t* src = (const uint8_t*)buf + done;
		int rc;

		if (within == 0 && chunk == fs->block_size) {
			rc = block_write_bytes(fs->block_device, base, chunk, src);
		} else {
			uint8_t* tmp = kmalloc(fs->block_size, fs->block_size);

			if (!tmp) {
				goto out;
			}

			if (block_read_bytes(fs->block_device, base, fs->block_size, tmp) != BLOCK_OK) {
				kfree(tmp);
				goto out;
			}

			memcpy(tmp + within, src, chunk);
			rc = block_write_bytes(fs->block_device, base, fs->block_size, tmp);
			kfree(tmp);
		}

		if (rc != BLOCK_OK) {
			goto out;
		}

		done += chunk;
		pos += chunk;
	}

	if (!wrote_meta) {
		hdr.mtime = now;
		hdr.ctime = now;

		if (ext2_write_inode(fs, f->inum, &hdr) != BLOCK_OK) {
			goto out;
		}
	}

	if (end > f->size) {
		f->size = end;
	}

	rc_ret = (int)len;

out:
	if (rc_ret < 0 && (claimed_count || wrote_meta)) {
		uint32_t freed = 0;

		for (uint32_t i = 0; i < claimed_count; i++) {
			uint32_t got = 0;

			if (ext2_free_index(fs, &hdr, claimed[i], &got) == 0) {
				freed += got;

				if (claimed[i] < EXT2_NDIR_BLOCKS) {
					f->block[claimed[i]] = 0;
				}
			}
		}

		if (freed) {
			uint32_t drop = freed * spb;

			hdr.blocks = drop > hdr.blocks ? 0 : hdr.blocks - drop;
		}

		hdr.size = (uint32_t)orig_size;
		hdr.size_high = fs->large_files ? (uint32_t)(orig_size >> 32) : 0;
		hdr.mtime = orig_mtime;
		hdr.ctime = orig_ctime;

		ext2_write_inode(fs, f->inum, &hdr);
	}

	kfree(claimed);

	return rc_ret;
}

static int ext2_resize(void* file_impl, uint64_t new_size) {
	if (!file_impl) {
		return PANUTIERRNO_INVALIDARG;
	}

	ext2_file_t* f = file_impl;
	ext2_t* fs = f->fs;

	if (!fs || !fs->block_device || !fs->superblock) {
		return PANUTIERRNO_INVALIDARG;
	}

	if (fs->read_only) {
		return PANUTIERRNO_NOTSUPPORTED;
	}

	ext2_inode_hdr_t hdr;

	if (ext2_read_inode(fs, f->inum, &hdr) != 0) {
		return PANUTIERRNO_NOTFOUND;
	}

	if ((hdr.mode & EXT2_S_IFMT) != EXT2_S_IFREG) {
		return PANUTIERRNO_UNSUPPORTEDOP; // ftruncate needs a regular file
	}

	int rc = ext2_inode_resize(fs, &hdr, new_size);
	if (rc != 0) {
		return rc;
	}

	ext2_stamp(&hdr, false, true, true);

	if (ext2_write_inode(fs, f->inum, &hdr) != BLOCK_OK) {
		return PANUTIERRNO_PLAINERR;
	}

	f->size = new_size;
	memcpy(f->block, hdr.block, sizeof(f->block));

	return 0;
}

static int ext2_readdir(void* fs_impl, inode_t* dir, dirent_entry_t* out, size_t* cursor) {
	ext2_t* fs = fs_impl;

	if (!fs || !dir || !out || !cursor) {
		return -1;
	}

	ext2_inode_t* di = dir->impl;
	if (!di || di->fs != fs) {
		return -1;
	}

	ext2_inode_hdr_t hdr;

	if (ext2_read_inode(fs, di->inum, &hdr) != 0) {
		return -1;
	}

	if ((hdr.mode & EXT2_S_IFMT) != EXT2_S_IFDIR) {
		return -1;
	}

	ext2_touch_atime(fs, di->inum, &hdr);

	uint64_t dsize;

	if (fs->cached_dir_inode != di->inum) {
		// mke2fs gives a fresh empty directory no blocks at all, so a zero
		// length is normal here rather than damage
		uint64_t len = 0;
		if (ext2_inode_length(fs, &hdr, &len) != 0) {
			return -1;
		}

		fs->cached_dir_inode = di->inum;
		fs->cached_dir_size = len;
		dsize = len;

		memcpy(fs->cached_dir_blocks, hdr.block, sizeof(fs->cached_dir_blocks));
		fs->cached_dir_block = 0;
	} else {
		dsize = fs->cached_dir_size;
	}

	if (dsize == 0) {
		return 1;
	}

	if (!fs->dir_buf) {
		return -1;
	}

	while (*cursor < dsize) {
		uint64_t off = *cursor;
		uint32_t block_index = (uint32_t)(off / fs->block_size);
		uint32_t in_block = (uint32_t)(off % fs->block_size);

		if (fs->cached_dir_block != block_index + 1) {
			uint32_t phys;

			if (ext2_map_block(fs, fs->cached_dir_blocks, block_index, &phys) != 0 ||
				ext2_read_block(fs, phys, fs->dir_buf) != BLOCK_OK) {
				fs->cached_dir_block = 0;
				*cursor = ((uint64_t)block_index + 1) * fs->block_size;
				continue;
			}

			fs->cached_dir_block = block_index + 1;
		}

		ext2_dirent_hdr_t d;
		uint32_t hdr_len = ext2_dirent_hdr_len(fs);
		int st = ext2_dirent_at(fs, fs->dir_buf, in_block, &d);
		if (st != 1) {
			uint32_t scan = 0;
			bool recovered = false;

			while (scan < fs->block_size) {
				ext2_dirent_hdr_t r;

				if (ext2_dirent_at(fs, fs->dir_buf, scan, &r) != 1) {
					break;
				}

				uint32_t next_scan = scan + r.rec_len;
				if (in_block >= scan && in_block < next_scan) {
					*cursor = ((uint64_t)block_index * fs->block_size) + next_scan;
					recovered = true;
					break;
				}

				scan = next_scan;
			}

			if (!recovered) {
				fs->cached_dir_block = 0;
				*cursor = ((uint64_t)block_index + 1) * fs->block_size;
			}
			
			continue;
		}

		if (d.inode == 0 ||
			d.name_len == 0 ||
			d.name_len > d.rec_len - hdr_len) {
			*cursor = off + d.rec_len;
			continue;
		}

		ext2_inode_hdr_t child;

		if (ext2_read_inode(fs, d.inode, &child) != 0 || child.dtime != 0) {
			*cursor = off + d.rec_len;
			continue;
		}

		uint16_t fmt = child.mode & EXT2_S_IFMT;

		if (fmt != EXT2_S_IFDIR && fmt != EXT2_S_IFREG) {
			*cursor = off + d.rec_len;
			continue;
		}

		size_t name_max = sizeof(out->name) - 1;
		size_t n = d.name_len;

		if (n > name_max) {
			n = name_max;
		}

		memcpy(out->name, fs->dir_buf + in_block + hdr_len, n);
		out->name[n] = '\0';

		out->type = (fmt == EXT2_S_IFDIR) ? INODE_DIR : INODE_FILE;

		uint64_t len = 0;
		out->size = ext2_inode_length(fs, &child, &len) == 0 ? (size_t)len : 0;

		out->atime = (time_t)child.atime * 100;
		out->mtime = (time_t)child.mtime * 100;
		out->ctime = (time_t)child.ctime * 100;

		*cursor = off + d.rec_len;

		return 0;
	}

	*cursor = dsize;

	return 1;
}

static void ext2_close(void* file_impl) {
	ext2_file_t* f = file_impl;

	if (!f) {
		return;
	}

	ext2_sync(f->fs);

	kfree(f);
}

static void ext2_finish(void* fs_impl) {
	ext2_t* fs = fs_impl;
	if (!fs) {
		return;
	}

	if (!fs->read_only) {
		if (ext2_sync(fs) == PANUTIERRNO_PLAINSUCCESS) {
			fs->superblock->state = EXT2_STATE_CLEAN;
			if (block_write_bytes(fs->block_device, 1024, sizeof(ext2_superblock_t), fs->superblock) == BLOCK_OK) {
				block_flush(fs->block_device);
			}
		}
	}

	while (fs->inode_list) {
		ext2_inode_t* next = fs->inode_list->next;
		kfree(fs->inode_list);
		fs->inode_list = next;
	}

	if (fs->root_node) {
		fs->root_node->impl = nullptr;
	}

	if (fs->gdt) {
		kfree(fs->gdt);
	}
	
	if (fs->superblock) {
		kfree(fs->superblock);
	}
	
	if (fs->cached_indirect_buf) {
		kfree(fs->cached_indirect_buf);
	}
	
	if (fs->dir_buf) {
		kfree(fs->dir_buf);
	}

	if (fs->block_bitmap.buf) {
		kfree(fs->block_bitmap.buf);
	}

	if (fs->inode_bitmap.buf) {
		kfree(fs->inode_bitmap.buf);
	}

	if (fs->pending_free) {
		kfree(fs->pending_free);
	}

	kfree(fs);
}

static const fs_ops_t ext2_ops = {
	.lookup = ext2_lookup,
	.create = ext2_create,
	.unlink = ext2_unlink,
	.rename = ext2_rename,
	.link = ext2_link,
	.open = ext2_open,
	.read = ext2_read,
	.write = ext2_write,
	.close = ext2_close,
	.finish = ext2_finish,
	.readdir = ext2_readdir,
	.resize = ext2_resize,
	.getattr = ext2_getattr,
	.setattr = ext2_setattr,
	.sync = ext2_sync,
};

int ext2_mount(const char* mountp, const char* blkdev) {
	block_dev_t* dev = block_find(blkdev);
	if (!dev) {
		return PANUTIERRNO_NOTFOUND;
	}

	// the smallest thing that can hold a superblock and one data block
	if (dev->block_count * dev->block_size < 2048) {
		return PANUTIERRNO_PLAINERR;
	}

	ext2_t* fs = kmalloc(sizeof(ext2_t), alignof(ext2_t));
	if (!fs) {
		return PANUTIERRNO_PLAINERR;
	}

	ext2_superblock_t* sb = kmalloc(sizeof(ext2_superblock_t), alignof(ext2_superblock_t));
	if (!sb) {
		kfree(fs);
		return PANUTIERRNO_PLAINERR;
	}

	if (block_read_bytes(dev, 1024, sizeof(ext2_superblock_t), sb) != BLOCK_OK) {
		goto fail;
	}

	fs->superblock = sb;
	fs->block_device = dev;
	fs->inode_list = nullptr;
	fs->pending_free = nullptr;
	fs->pending_free_count = 0;
	fs->pending_free_cap = 0;

	if (sb->magic != EXT2_MAGIC) {
		goto fail;
	}

	// there are only 0 and 1
	if (sb->rev_level > 1) {
		goto fail;
	}

	if (sb->log_block_size > 2) {
		goto fail;
	}

	fs->block_size = 1024 << sb->log_block_size;

	if (sb->blocks_count == 0 || sb->inodes_count == 0) {
		goto fail;
	}

	if (sb->blocks_per_group == 0 || sb->inodes_per_group == 0) {
		goto fail;
	}

	if (sb->blocks_per_group > 8 * fs->block_size) {
		goto fail;
	}

	if (sb->inodes_per_group > 8 * fs->block_size) {
		goto fail;
	}

	if (fs->block_size == 1024) {
		if (sb->first_data_block != 1) {
			goto fail;
		}
	} else {
		if (sb->first_data_block != 0) {
			goto fail;
		}
	}

	fs->first_data_block = sb->first_data_block;

	if (
		((uint64_t)sb->blocks_count * fs->block_size)
		>
	    ((uint64_t)dev->block_size * dev->block_count)
	) {
		goto fail;
	}

	fs->group_count = div_ceil_u32(sb->blocks_count - sb->first_data_block, sb->blocks_per_group);

	if (fs->group_count == 0) {
		goto fail;
	}

	// group_count * inodes_per_group overflows 32 bits well before a large
	// volume does, so this has to be widened too
	if ((uint64_t)sb->inodes_count > (uint64_t)fs->group_count * sb->inodes_per_group) {
		goto fail;
	}

	if (sb->rev_level == 0) {
		fs->inode_size = 128;
		fs->first_inode = 11;
		fs->incompat = 0;
		fs->ro_compat = 0;
	} else {
		uint32_t insz = sb->inode_size;

		if (insz < 128 || (insz & (insz - 1)) != 0 ||
		    insz > fs->block_size || insz > EXT2_MAX_INODE_SIZE) {
			goto fail;
		}

		if (sb->first_inode < 11 || sb->first_inode > sb->inodes_count) {
			goto fail;
		}

		fs->inode_size = insz;
		fs->first_inode = sb->first_inode;
		fs->incompat = sb->feature_incompat;
		fs->ro_compat = sb->feature_ro_compat;
	}

	if (fs->incompat & ~EXT2_INCOMPAT_SUPPORTED) {
		goto fail;
	}

	fs->has_filetype = (fs->incompat & EXT2_INCOMPAT_FILETYPE) != 0;
	fs->large_files = (fs->ro_compat & EXT2_RO_COMPAT_LARGE_FILE) != 0;

	fs->addrs_per_block = fs->block_size / 4;
	fs->inodes_per_block = fs->block_size / fs->inode_size;

	fs->cached_indirect_buf = kmalloc(fs->block_size, 1);
	if (!fs->cached_indirect_buf) {
		goto fail;
	}

	// held across readdir calls so a directory scan does not reallocate per entry
	fs->dir_buf = kmalloc(fs->block_size, 1);
	if (!fs->dir_buf) {
		goto fail;
	}

	// one bitmap block each, so interleaving a block allocation with an inode
	// allocation does not evict the other's dirty copy
	fs->block_bitmap.buf = kmalloc(fs->block_size, 1);
	if (!fs->block_bitmap.buf) {
		goto fail;
	}

	fs->inode_bitmap.buf = kmalloc(fs->block_size, 1);
	if (!fs->inode_bitmap.buf) {
		goto fail;
	}

	uint64_t gdt_bytes = (uint64_t)fs->group_count * sizeof(ext2_group_desc_t);
	uint64_t gdt_blocks = (gdt_bytes + fs->block_size - 1) / fs->block_size;

	if (gdt_blocks == 0 || gdt_blocks > UINT32_MAX) {
		goto fail;
	}

	// the table has to end inside the volume
	if ((uint64_t)fs->first_data_block + 1 + gdt_blocks > sb->blocks_count) {
		goto fail;
	}

	uint64_t gdt_alloc = gdt_blocks * fs->block_size;
	if (gdt_alloc == 0 || gdt_alloc > UINT32_MAX) {
		goto fail;
	}

	fs->gdt_blocks = (uint32_t)gdt_blocks;

	fs->gdt = kmalloc((uint32_t)gdt_alloc, fs->block_size);
	if (!fs->gdt) {
		goto fail;
	}

	for (uint32_t i = 0; i < fs->gdt_blocks; i++) {
		if (
			ext2_read_block(fs, fs->first_data_block + 1 + i,
			(uint8_t*)fs->gdt + (uint64_t)i * fs->block_size) != BLOCK_OK
		) {
			goto fail;
		}
	}

	if (ext2_validate_gdt(fs) != 0) {
		goto fail;
	}

	bool read_only = (fs->ro_compat & ~EXT2_RO_COMPAT_SUPPORTED) != 0 || sb->state != EXT2_STATE_CLEAN;

	fs->read_only = !EXT2_WRITES_IMPLEMENTED || read_only;

	inode_t* mountpoint = registry_resolve(registry_root(), mountp);
	if (!mountpoint || mountpoint->type != INODE_DIR) {
		goto fail;
	}

	// the mounted namespace gets its own root inode pointing at EXT2_ROOT_INO,
	// so resolution inside the mount starts from the filesystem root rather
	// than from the mountpoint
	inode_t* root_node = registry_inode_alloc(INODE_DIR);
	if (!root_node) {
		goto fail;
	}

	ext2_inode_t* root_inode = kmalloc(sizeof(ext2_inode_t), alignof(ext2_inode_t));
	if (!root_inode) {
		inode_unref(root_node);
		goto fail;
	}

	root_inode->fs = fs;
	root_inode->inum = EXT2_ROOT_INO;
	root_node->impl = root_inode;

	// only for finish()'s benefit: mount_attach takes its own reference on the
	// root inode, so this needs none of its own
	fs->root_node = root_node;

	if (mount_attach(mountpoint, &ext2_ops, fs, root_node) != 0) {
		fs->root_node = nullptr;
		root_node->impl = nullptr;
		kfree(root_inode);
		inode_unref(root_node);
		goto fail;
	}

	root_inode->next = fs->inode_list;
	fs->inode_list = root_inode;

	// mount_attach took its own reference, so hand back the one
	// registry_inode_alloc started with. the mount now holds the only one, and
	// mount_detach will drop it through inode_unref
	inode_unref(root_node);

	if (!fs->read_only) {
		sb->state = EXT2_STATE_MOUNTED;

		if (block_write_bytes(fs->block_device, 1024,
			sizeof(ext2_superblock_t), sb) != BLOCK_OK) {
			sb->state = EXT2_STATE_CLEAN;
			fs->read_only = true;
		}
	}

	return PANUTIERRNO_PLAINSUCCESS;

fail:
	if (fs->gdt) {
		kfree(fs->gdt);
	}

	if (fs->cached_indirect_buf) {
		kfree(fs->cached_indirect_buf);
	}

	if (fs->dir_buf) {
		kfree(fs->dir_buf);
	}

	if (fs->block_bitmap.buf) {
		kfree(fs->block_bitmap.buf);
	}

	if (fs->inode_bitmap.buf) {
		kfree(fs->inode_bitmap.buf);
	}

	if (fs->pending_free) {
		kfree(fs->pending_free);
	}

	kfree(sb);
	kfree(fs);
	return PANUTIERRNO_PLAINERR;
}
