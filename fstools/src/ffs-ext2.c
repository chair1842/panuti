/* SPDX-License-Identifier: BSD-3-Clause */

#include <panuti/blkinfo.h>
#include <panuti/syscall/syscallsf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include <panuti/handle.h>
#include <panuti/stat.h>
#include <panuti/inode_type.h>
#include <panuti/seek.h>

#define EXT2_MAGIC 0xEF53
#define EXT2_INCOMPAT_FILETYPE 0x0002
#define EXT2_RO_COMPAT_SPARSE_SUPER 0x0001
#define EXT2_STATE_CLEAN 1
#define EXT2_ROOT_INO 2
#define EXT2_FIRST_INO 11
#define EXT2_INODE_SIZE 128
#define EXT2_FT_DIR 2

typedef struct __attribute__((packed)) {
	uint32_t inodes_count;
	uint32_t blocks_count;
	uint32_t root_blocks_count;
	uint32_t free_blocks_count;
	uint32_t free_inodes_count;
	uint32_t first_data_block;
	uint32_t log_block_size;
	uint32_t log_frag_size;
	uint32_t blocks_per_group;
	uint32_t frags_per_group;
	uint32_t inodes_per_group;
	uint32_t mtime;
	uint32_t wtime;
	uint16_t mnt_count;
	int16_t max_mnt_count;
	uint16_t magic;
	uint16_t state;
	uint16_t errors;
	uint16_t minor_rev_level;
	uint32_t lastcheck;
	uint32_t checkinterval;
	uint32_t creator_os;
	uint32_t rev_level;
	uint16_t def_resuid;
	uint16_t def_resgid;
	uint32_t first_inode;
	uint16_t inode_size;
	uint16_t block_group_nr;
	uint32_t feature_compat;
	uint32_t feature_incompat;
	uint32_t feature_ro_compat;
	uint8_t uuid[16];
	char volume_name[16];
	char last_mounted[64];
	uint32_t algo_bitmap;
	uint8_t prealloc_blocks;
	uint8_t prealloc_dir_blocks;
	uint16_t padding1;
	uint8_t reserved[816];
} ext2_superblock_t;

typedef struct __attribute__((packed)) {
	uint32_t block_bitmap;
	uint32_t inode_bitmap;
	uint32_t inode_table;
	uint16_t free_blocks_count;
	uint16_t free_inodes_count;
	uint16_t used_dirs_count;
	uint16_t pad;
	uint8_t reserved[12];
} ext2_group_desc_t;

typedef struct __attribute__((packed)) {
	uint16_t mode;
	uint16_t uid;
	uint32_t size;
	uint32_t atime;
	uint32_t ctime;
	uint32_t mtime;
	uint32_t dtime;
	uint16_t gid;
	uint16_t links_count;
	uint32_t blocks;
	uint32_t flags;
	uint32_t osd1;
	uint32_t block[15];
	uint32_t generation;
	uint32_t file_acl;
	uint32_t dir_acl;
	uint32_t faddr;
	uint8_t osd2[12];
} ext2_inode_t;

typedef struct __attribute__((packed)) {
	uint32_t inode;
	uint16_t rec_len;
	uint8_t name_len;
	uint8_t file_type;
	char name[4];
} ext2_dir_entry_t;

static const char HELP[] =
	"ffs-ext2 - a fstools utility\n\n"
	"ffs-ext2 formats a block device to ext2\n\n"
	"usage:\n"
	"  ffs-ext2 [-b size] [-i bytes_per_inode] <blkdev>\n\n"
	"args:\n"
	"  <blkdev> - block device to format, such as /dvc/pata/0\n"
	"  -b size - block size in bytes (default: 1024)\n"
	"  -i bytesperinode - bytes per inode ratio (default: 4096)\n"
	"  -h - prints this help message\n";

static int is_sparse_super(uint32_t group) {
	if (group == 0 || group == 1) {
		return 1;
	}

	uint32_t bases[] = {3, 5, 7};
	for (int i = 0; i < 3; i++) {
		uint32_t val = bases[i];
		while (val <= group) {
			if (val == group) {
				return 1;
			}

			if (val > UINT32_MAX / bases[i]) {
				break;
			}

			val *= bases[i];
		}
	}

	return 0;
}

int main(int argc, char** argv) {
	uint32_t block_size = 1024;
	uint32_t bytes_per_inode = 4096;
	const char* path = NULL;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0) {
			printf("%s", HELP);
			return 0;
		} else if (strcmp(argv[i], "-b") == 0 || strcmp(argv[i], "-i") == 0) {
			int is_block = strcmp(argv[i], "-b") == 0;
			unsigned int value = 0;

			if (i + 1 >= argc) {
				printf("fstools: ffs-ext2: option '%s' requires an argument\n", argv[i]);
				return -1;
			}

			const char* arg = argv[++i];

			if (arg[0] == '\0') {
				printf("fstools: ffs-ext2: option '%s' requires a number\n", argv[i - 1]);
				return -1;
			}

			for (int o = 0; arg[o] != '\0'; o++) {
				if (arg[o] < '0' || arg[o] > '9') {
					printf("fstools: ffs-ext2: '%s' is not a number\n", arg);
					return -1;
				}

				if (value > (UINT32_MAX - (unsigned int)(arg[o] - '0')) / 10) {
					printf("fstools: ffs-ext2: '%s' is too large\n", arg);
					return -1;
				}

				value = value * 10 + (unsigned int)(arg[o] - '0');
			}

			if (is_block) {
				block_size = (uint32_t)value;
			} else {
				bytes_per_inode = (uint32_t)value;
			}
		} else if (argv[i][0] == '-') {
			printf("fstools: ffs-ext2: invalid option '%s'\n", argv[i] + 1);
			return -1;
		} else {
			if (path != NULL) {
				printf("fstools: ffs-ext2: too many arguments\n");
				return -1;
			}

			path = argv[i];
		}
	}

	if (!path) {
		printf("fstools: ffs-ext2: missing block device\n");
		printf("%s", HELP);
		return -1;
	}

	if (block_size != 1024 && block_size != 2048 && block_size != 4096) {
		printf("fstools: ffs-ext2: unsupported block size\n");
		return -1;
	}

	if (bytes_per_inode == 0) {
		printf("fstools: ffs-ext2: bytes per inode must be greater than zero\n");
		return -1;
	}

	dirent_entry_t st;
	if (stat(path, &st) != 0) {
		printf("fstools: ffs-ext2: %s: cannot stat block device\n", path);
		return -1;
	}

	if (st.type != INODE_BLOCK) {
		printf("fstools: ffs-ext2: %s: not a block device\n", path);
		return -1;
	}

	int fd = handle_open(path);
	if (fd < 0) {
		printf("fstools: ffs-ext2: %s: cannot open block device\n", path);
		return -1;
	}

	blkinfo_t info;

	if (panutisysf_blkinfo(fd, &info) < 0) {
		handle_close(fd);
		printf("fstools: ffs-ext2: %s: cannot get block info\n", path);
		return -1;
	}

	uint64_t dev_size = (uint64_t)info.blksize * info.blkcount;

	if (dev_size == 0) {
		handle_close(fd);
		printf("fstools: ffs-ext2: %s: cannot determine device size\n", path);
		return -1;
	}

	uint64_t total_blocks64 = dev_size / block_size;

	if (total_blocks64 > UINT32_MAX) {
		handle_close(fd);
		printf("fstools: ffs-ext2: device is too large\n");
		return -1;
	}

	uint32_t total_blocks = (uint32_t)total_blocks64;
	uint32_t first_data_block = (block_size == 1024) ? 1 : 0;

	if (total_blocks <= first_data_block) {
		handle_close(fd);
		printf("fstools: ffs-ext2: device is too small\n");
		return -1;
	}

	uint32_t blocks_per_group = block_size * 8;
	uint64_t usable_blocks = total_blocks - first_data_block;
	uint32_t group_count = (uint32_t)((usable_blocks + blocks_per_group - 1) / blocks_per_group);
	if (group_count == 0) {
		handle_close(fd);
		printf("fstools: ffs-ext2: invalid group count\n");
		return -1;
	}

	uint32_t group_table_blocks = (uint32_t)(((uint64_t)group_count * 32 + block_size - 1) / block_size);
	uint32_t inode_size = EXT2_INODE_SIZE;
	uint64_t desired_inodes = ((uint64_t)total_blocks * block_size) / bytes_per_inode;
	if (desired_inodes < 11) {
		desired_inodes = 11;
	}

	uint64_t inodes_per_group64 = (desired_inodes + group_count - 1) / group_count;
	if (inodes_per_group64 < 16) {
		inodes_per_group64 = 16;
	}

	if (inodes_per_group64 > block_size * 8ULL) {
		handle_close(fd);
		printf("fstools: ffs-ext2: too many inodes per group\n");
		return -1;
	}

	uint32_t inodes_per_group = (uint32_t)inodes_per_group64;
	uint64_t total_inodes64 = (uint64_t)inodes_per_group * group_count;
	if (total_inodes64 > UINT32_MAX) {
		handle_close(fd);
		printf("fstools: ffs-ext2: too many inodes\n");
		return -1;
	}

	uint32_t total_inodes = (uint32_t)total_inodes64;
	uint32_t inode_table_blocks = (uint32_t)(((uint64_t)inodes_per_group * inode_size + block_size - 1) / block_size);

	uint8_t uuid[16] = {0};
	int r_fd = handle_open("/dvc/random");
	if (r_fd >= 0) {
		handle_read(r_fd, uuid, 16);
		handle_close(r_fd);
	}

	ext2_superblock_t sb;
	memset(&sb, 0, sizeof(sb));

	sb.inodes_count = total_inodes;
	sb.blocks_count = total_blocks;
	sb.root_blocks_count = 0;
	sb.free_blocks_count = 0;
	sb.free_inodes_count = 0;
	sb.first_data_block = first_data_block;
	sb.log_block_size = block_size == 1024 ? 0 : block_size == 2048 ? 1 : 2;
	sb.log_frag_size = sb.log_block_size;
	sb.blocks_per_group = blocks_per_group;
	sb.frags_per_group = blocks_per_group;
	sb.inodes_per_group = inodes_per_group;
	sb.magic = EXT2_MAGIC;
	sb.state = EXT2_STATE_CLEAN;
	sb.errors = 1;
	sb.rev_level = 1;
	sb.first_inode = EXT2_FIRST_INO;
	sb.inode_size = inode_size;
	sb.feature_incompat = EXT2_INCOMPAT_FILETYPE;
	sb.feature_ro_compat = EXT2_RO_COMPAT_SPARSE_SUPER;
	sb.max_mnt_count = -1;

	memcpy(sb.uuid, uuid, 16);
	uint8_t* group_buf = (uint8_t*)calloc(1, block_size);

	if (!group_buf) {
		handle_close(fd);
		printf("fstools: ffs-ext2: out of memory\n");
		return -1;
	}

	uint32_t free_blocks_total = 0;
	uint32_t free_inodes_total = 0;

	ext2_group_desc_t* gds = (ext2_group_desc_t*)calloc(group_count, sizeof(ext2_group_desc_t));
	if (!gds) {
		free(group_buf);
		handle_close(fd);
		printf("fstools: ffs-ext2: out of memory\n");
		return -1;
	}

	uint32_t root_data_block = 0;
	for (uint32_t g = 0; g < group_count; g++) {
		uint64_t g_base64 = (uint64_t)first_data_block + (uint64_t)g * blocks_per_group;
		uint32_t g_base = (uint32_t)g_base64;
		uint32_t g_blocks = total_blocks - g_base;

		if (g_blocks > blocks_per_group) {
			g_blocks = blocks_per_group;
		}

		int has_sb = is_sparse_super(g);
		uint32_t sb_backup_blocks = has_sb ? (1 + group_table_blocks) : 0;
		uint64_t bb_off64 = (uint64_t)g_base + sb_backup_blocks;
		uint64_t ib_off64 = bb_off64 + 1;
		uint64_t it_off64 = ib_off64 + 1;
		uint64_t used_meta = (uint64_t)sb_backup_blocks + 2 + inode_table_blocks;
		if (g == 0) {
			used_meta++;
		}

		if (used_meta > g_blocks || it_off64 + inode_table_blocks > UINT32_MAX) {
			free(gds);
			free(group_buf);
			handle_close(fd);

			printf("fstools: ffs-ext2: group %u is too small for metadata\n", g);
			return -1;
		}

		gds[g].block_bitmap = (uint32_t)bb_off64;
		gds[g].inode_bitmap = (uint32_t)ib_off64;
		gds[g].inode_table = (uint32_t)it_off64;
		gds[g].free_blocks_count = (uint16_t)(g_blocks - used_meta);
		gds[g].free_inodes_count = (uint16_t)(inodes_per_group - (g == 0 ? 10 : 0));
		gds[g].used_dirs_count = (g == 0) ? 1 : 0;
		gds[g].pad = 0;

		if (g == 0) {
			root_data_block = gds[g].inode_table + inode_table_blocks;
		}

		free_blocks_total += gds[g].free_blocks_count;
		free_inodes_total += gds[g].free_inodes_count;
	}

	sb.free_blocks_count = free_blocks_total;
	sb.free_inodes_count = free_inodes_total;

	if (handle_seek(fd, 1024, SEEK_SET) < 0 || handle_write(fd, &sb, sizeof(sb)) != sizeof(sb)) {
		printf("fstools: ffs-ext2: failed writing superblock\n");
		goto fail;
	}

	uint32_t gd_bytes = group_count * sizeof(ext2_group_desc_t);
	uint32_t gd_blocks_needed = (gd_bytes + block_size - 1) / block_size;
	for (uint32_t b = 0; b < gd_blocks_needed; b++) {
		memset(group_buf, 0, block_size);

		uint32_t copy_len = gd_bytes - b * block_size;
		if (copy_len > block_size) {
			copy_len = block_size;
		}

		memcpy(group_buf, ((uint8_t*)gds) + (uint64_t)b * block_size, copy_len);

		uint64_t target_offset = (uint64_t)(first_data_block + 1 + b) * block_size;
		if (handle_seek(fd, (int64_t)target_offset, SEEK_SET) < 0 || handle_write(fd, group_buf, block_size) != block_size) {
			printf("fstools: ffs-ext2: failed writing group descriptors\n");
			goto fail;
		}
	}

	for (uint32_t g = 1; g < group_count; g++) {
		if (!is_sparse_super(g)) {
			continue;
		}

		uint32_t g_base = first_data_block + g * blocks_per_group;

		memset(group_buf, 0, block_size);
		memcpy(group_buf, &sb, sizeof(sb));

		uint64_t target_offset = (uint64_t)g_base * block_size;

		if (handle_seek(fd, (int64_t)target_offset, SEEK_SET) < 0 || handle_write(fd, group_buf, block_size) != block_size) {
			printf("fstools: ffs-ext2: failed writing backup superblock\n");
			goto fail;
		}

		for (uint32_t b = 0; b < gd_blocks_needed; b++) {
			memset(group_buf, 0, block_size);
			uint32_t copy_len = gd_bytes - b * block_size;

			if (copy_len > block_size) {
				copy_len = block_size;
			}

			memcpy(group_buf, ((uint8_t*)gds) + (uint64_t)b * block_size, copy_len);
			target_offset = (uint64_t)(g_base + 1 + b) * block_size;
			if (handle_seek(fd, (int64_t)target_offset, SEEK_SET) < 0 || handle_write(fd, group_buf, block_size) != block_size) {
				printf("fstools: ffs-ext2: failed writing backup descriptors\n");
				goto fail;
			}
		}
	}

	for (uint32_t g = 0; g < group_count; g++) {
		uint32_t g_base = first_data_block + g * blocks_per_group;
		uint32_t g_blocks = total_blocks - g_base;

		if (g_blocks > blocks_per_group) {
			g_blocks = blocks_per_group;
		}

		int has_sb = is_sparse_super(g);

		uint32_t bb_off = gds[g].block_bitmap;
		uint32_t ib_off = gds[g].inode_bitmap;
		uint32_t it_off = gds[g].inode_table;

		uint32_t used_meta = (has_sb ? 1 + group_table_blocks : 0) + 2 + inode_table_blocks;
		if (g == 0) {
			used_meta++;
		}

		memset(group_buf, 0, block_size);
		for (uint32_t b = 0; b < used_meta; b++) {
			group_buf[b / 8] |= (uint8_t)(1u << (b % 8));
		}

		for (uint32_t b = g_blocks; b < blocks_per_group; b++) {
			group_buf[b / 8] |= (uint8_t)(1u << (b % 8));
		}

		if (
			handle_seek(fd, (int64_t)bb_off * block_size, SEEK_SET) < 0 ||
			handle_write(fd, group_buf, block_size) != block_size
		) {
			printf("fstools: ffs-ext2: failed writing block bitmap\n");
			goto fail;
		}

		memset(group_buf, 0, block_size);

		if (g == 0) {
			for (uint32_t ino = 1; ino <= 10; ino++) {
				uint32_t idx = ino - 1;
				group_buf[idx / 8] |= (uint8_t)(1u << (idx % 8));
			}
		}

		for (uint32_t i = inodes_per_group; i < block_size * 8; i++) {
			group_buf[i / 8] |= (uint8_t)(1u << (i % 8));
		}

		if (handle_seek(fd, (int64_t)ib_off * block_size, SEEK_SET) < 0 ||
			handle_write(fd, group_buf, block_size) != block_size) {

			printf("fstools: ffs-ext2: failed writing inode bitmap\n");
			goto fail;
		}

		memset(group_buf, 0, block_size);
		for (uint32_t b = 0; b < inode_table_blocks; b++) {
			if (
				handle_seek(fd, (int64_t)(it_off + b) * block_size, SEEK_SET) < 0 ||
				handle_write(fd, group_buf, block_size) != block_size
			) {
				printf("fstools: ffs-ext2: failed initializing inode table\n");
				goto fail;
			}
		}
	}

	ext2_inode_t root_inode;
	memset(&root_inode, 0, sizeof(root_inode));

	root_inode.mode = 0x4000 | 0755;
	root_inode.uid = 0;
	root_inode.gid = 0;
	root_inode.size = block_size;
	root_inode.links_count = 2;
	root_inode.blocks = block_size / 512;
	root_inode.block[0] = root_data_block;
	
	uint64_t root_inode_offset = (uint64_t)gds[0].inode_table * block_size + sizeof(ext2_inode_t);
	if (
		handle_seek(fd, (int64_t)root_inode_offset, SEEK_SET) < 0 ||
		handle_write(fd, &root_inode, sizeof(root_inode)) != sizeof(root_inode)
	) {

		printf("fstools: ffs-ext2: failed writing root inode\n");
		goto fail;
	}

	memset(group_buf, 0, block_size);
	
	ext2_dir_entry_t* dot = (ext2_dir_entry_t*)group_buf;
	dot->inode = EXT2_ROOT_INO;
	dot->rec_len = 12;
	dot->name_len = 1;
	dot->file_type = EXT2_FT_DIR;
	memcpy(dot->name, ".", 1);

	ext2_dir_entry_t* dotdot = (ext2_dir_entry_t*)(group_buf + 12);
	dotdot->inode = EXT2_ROOT_INO;
	dotdot->rec_len = block_size - 12;
	dotdot->name_len = 2;
	dotdot->file_type = EXT2_FT_DIR;
	memcpy(dotdot->name, "..", 2);

	if (handle_seek(fd, (int64_t)root_data_block * block_size, SEEK_SET) < 0 ||
		handle_write(fd, group_buf, block_size) != block_size
	) {
		printf("fstools: ffs-ext2: failed writing root directory\n");
		goto fail;
	}

	free(gds);
	free(group_buf);
	handle_close(fd);

	printf("fstools: ffs-ext2: formatted %s\n", path);
	return 0;
fail:
	free(gds);
	free(group_buf);
	handle_close(fd);

	printf("fstools: ffs-ext2: formatting failed\n");
	return -1;
}
