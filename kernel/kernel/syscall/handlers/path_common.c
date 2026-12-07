/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "path_common.h"
#include <string.h>
#include <panuti/errno.h>

#define HPATH_MAX_DEPTH 64
#define HPATH_SCRATCH 1024

int build_inode_path(inode_t* node, char* buf, size_t len) {
	inode_t* root = registry_root();

	if (!node) {
		if (len < 1) {
			return PANUTIERRNO_INVALIDADDR;
		}
		
		buf[0] = '\0';
		return 0;
	}

	if (node == root) {
		if (len < 2) {
			return PANUTIERRNO_INVALIDADDR;
		}
		
		buf[0] = '/';
		buf[1] = '\0';
		return 0;
	}

	char scratch[HPATH_SCRATCH];
	uint32_t offs[HPATH_MAX_DEPTH];
	int ncomp = 0;
	size_t packed = 0;
	inode_t* cur = node;

	while (cur != root) {
		inode_t* named = cur;
		inode_t* parent = cur->parent;

		if (cur->mnt && cur->mnt->root == cur) {
			named = cur->mnt->mountpoint;
			parent = named ? named->parent : nullptr;
		}

		if (!parent) {
			break;
		}

		dirent_t* self = nullptr;
		for (dirent_t* d = parent->children; d; d = d->next) {
			if (d->inode == named) {
				self = d;
				break;
			}
		}

		if (!self) {
			if (len < 1) {
				return PANUTIERRNO_INVALIDADDR;
			}
			
			buf[0] = '\0';
			return 0;
		}

		size_t nl = self->name_len;
		if (nl == 0 || nl >= REG_MAX_NAME_LEN) {
			if (len < 1) {
				return PANUTIERRNO_INVALIDADDR;
			}
			
			buf[0] = '\0';
			return 0;
		}

		if (ncomp == HPATH_MAX_DEPTH || packed + nl + 1 > sizeof(scratch)) {
			if (len < 1) {
				return PANUTIERRNO_INVALIDADDR;
			}
			
			buf[0] = '\0';
			return 0;
		}

		offs[ncomp] = (uint32_t)packed;
		memcpy(scratch + packed, self->name, nl + 1);
		packed += nl + 1;
		ncomp++;
		cur = parent;
	}

	if (cur != root || ncomp == 0) {
		if (len < 1) {
			return PANUTIERRNO_INVALIDADDR;
		}
		
		buf[0] = '\0';
		return 0;
	}

	size_t total = 1;
	for (int i = 0; i < ncomp; i++) {
		total += strlen(scratch + offs[i]);
		if (i > 0) {
			total += 1;
		}
	}

	if (total >= len) {
		return PANUTIERRNO_INVALIDADDR;
	}

	size_t pos = 0;
	buf[pos++] = '/';
	for (int i = ncomp - 1; i >= 0; i--) {
		size_t nl = strlen(scratch + offs[i]);
		memcpy(buf + pos, scratch + offs[i], nl);
		pos += nl;
		if (i > 0) {
			buf[pos++] = '/';
		}
	}

	buf[pos] = '\0';
	return 0;
}
