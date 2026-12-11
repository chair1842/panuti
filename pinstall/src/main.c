/* SPDX-License-Identifier: BSD-3-Clause */

#include "copy.h"
#include <panuti/blkinfo.h>
#include <panuti/dirent.h>
#include <panuti/handle.h>
#include <panuti/seek.h>
#include <panuti/stat.h>
#include <panuti/stream.h>
#include <panuti/syscall/syscallsf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/mount.h>

#define DVC_ROOT "/dvc"
#define PARDET_PATH "/dvc/pardetr"
#define GRUBBOOT_PATH "/dkr/install/grubboot.bin"
#define FFSEXT2_PATH "/dkr/usr/bin/ffs-ext2"

#define DISK_PATH_MAX 128
#define MAX_DISK_OPTIONS 16

#define SECTOR_SIZE 512u
#define PARTITION_START_LBA 2048u
#define MBR_TABLE_OFFSET 446u
#define MBR_ENTRY_COUNT 4u
#define MBR_ENTRY_SIZE 16u
#define MBR_SIGNATURE_OFFSET 510u
#define MBR_SIGNATURE 0xAA55u
#define MBR_STATUS_BOOTABLE 0x80u
#define MBR_TYPE_LINUX 0x83u

static void format_size(unsigned long long bytes, char* buffer) {
	unsigned long long value;
	char* unit;
	unsigned long long divisor;

	if (bytes >= 1024ULL * 1024 * 1024) {
		divisor = 1024ULL * 1024 * 1024;
		unit = "GiB";
	} else if (bytes >= 1024ULL * 1024) {
		divisor = 1024ULL * 1024;
		unit = "MiB";
	} else if (bytes >= 1024) {
		divisor = 1024;
		unit = "KiB";
	} else {
		divisor = 1;
		unit = "B";
	}

	value = bytes / divisor;

	{
		char temp[32];
		int i = 0;
		int j = 0;

		if (value == 0) {
			temp[i++] = '0';
		}

		while (value > 0) {
			temp[i++] = '0' + (value % 10);
			value /= 10;
		}

		while (i > 0) {
			buffer[j++] = temp[--i];
		}

		buffer[j++] = ' ';

		while (*unit) {
			buffer[j++] = *unit++;
		}

		buffer[j] = '\0';
	}
}

static unsigned long copied_files;

static char disk_path[DISK_PATH_MAX];
static char part_path[DISK_PATH_MAX];

typedef struct {
	char path[DISK_PATH_MAX];
	unsigned long long bytes;
} disk_option_t;

static int join_path(char* out, size_t cap, const char* dir, const char* name) {
	size_t dirlen = strlen(dir);
	size_t namelen = strlen(name);

	if (dirlen + 1 + namelen + 1 > cap) {
		return -1;
	}

	memcpy(out, dir, dirlen);
	out[dirlen] = '/';
	memcpy(out + dirlen + 1, name, namelen + 1);
	return 0;
}

static int make_partition_path(const char* disk, char* out, size_t cap) {
	size_t len = strlen(disk);

	if (len + 3 > cap) {
		return -1;
	}

	memcpy(out, disk, len);
	out[len] = 'p';
	out[len + 1] = '1';
	out[len + 2] = '\0';
	return 0;
}

static int is_partition_name(const char* name) {
	size_t len = strlen(name);

	return len >= 2 && name[len - 2] == 'p' && name[len - 1] >= '1' && name[len - 1] <= '4';
}

static int query_disk_size(const char* path, unsigned long long* bytes_out) {
	blkinfo_t info;
	int fd = handle_open(path);

	if (fd < 0) {
		return -1;
	}

	if (panutisysf_blkinfo(fd, &info) < 0) {
		handle_close(fd);
		return -1;
	}

	handle_close(fd);
	*bytes_out = (unsigned long long)info.blkcount * info.blksize;
	return 0;
}

static void add_disk_option(disk_option_t* options, int* count, int max, const char* path) {
	unsigned long long bytes;
	size_t len;

	if (*count >= max) {
		return;
	}

	if (query_disk_size(path, &bytes) != 0) {
		return;
	}

	len = strlen(path);
	if (len >= sizeof(options[*count].path)) {
		return;
	}

	memcpy(options[*count].path, path, len + 1);
	options[*count].bytes = bytes;
	(*count)++;
}

static int collect_disks(disk_option_t* options, int max) {
	dirent_entry_t entry;
	int root = handle_open(DVC_ROOT);
	int count = 0;

	if (root < 0) {
		return -1;
	}

	while (readdir(root, &entry) == 0) {
		char child[DISK_PATH_MAX];
		int dir;

		if (entry.name[0] == '.') {
			continue;
		}

		if (join_path(child, sizeof(child), DVC_ROOT, entry.name) != 0) {
			continue;
		}

		if (entry.type == INODE_BLOCK) {
			if (!is_partition_name(entry.name)) {
				add_disk_option(options, &count, max, child);
			}
			continue;
		}

		if (entry.type != INODE_DIR || strcmp(entry.name, "cdrom") == 0) {
			continue;
		}

		dir = handle_open(child);
		if (dir < 0) {
			continue;
		}

		dirent_entry_t child_entry;
		while (readdir(dir, &child_entry) == 0) {
			char path[DISK_PATH_MAX];

			if (child_entry.name[0] == '.' || child_entry.type != INODE_BLOCK) {
				continue;
			}

			if (is_partition_name(child_entry.name)) {
				continue;
			}

			if (join_path(path, sizeof(path), child, child_entry.name) == 0) {
				add_disk_option(options, &count, max, path);
			}
		}

		handle_close(dir);
	}

	handle_close(root);
	return count;
}

static int read_line(int stream, char* buffer, size_t cap) {
	size_t used = 0;

	if (cap == 0) {
		return -1;
	}

	for (;;) {
		char c;
		int n = stream_read(stream, &c, 1);

		if (n < 0) {
			return -1;
		}

		if (n == 0 || c == '\n') {
			break;
		}

		if (c == '\r') {
			continue;
		}

		if (used + 1 < cap) {
			buffer[used++] = c;
		}
	}

	buffer[used] = '\0';
	return (int)used;
}

static void trim_line(char* line) {
	char* start = line;

	while (*start == ' ' || *start == '\t') {
		start++;
	}

	if (start != line) {
		memmove(line, start, strlen(start) + 1);
	}

	char* end = line + strlen(line);
	while (end > line && (end[-1] == ' ' || end[-1] == '\t')) {
		*--end = '\0';
	}
}

static int all_digits(const char* text) {
	if (*text == '\0') {
		return 0;
	}

	for (; *text; text++) {
		if (*text < '0' || *text > '9') {
			return 0;
		}
	}

	return 1;
}

static int prompt_disk_path(char* out, size_t cap) {
	disk_option_t options[MAX_DISK_OPTIONS];
	int count = collect_disks(options, MAX_DISK_OPTIONS);

	if (count < 0) {
		printf("pinstall: could not read %s\n", DVC_ROOT);
		return -1;
	}

	if (count == 0) {
		printf("pinstall: no installable disks found under %s\n", DVC_ROOT);
		return -1;
	}

	printf("Available disks:\n");
	for (int i = 0; i < count; i++) {
		char sizef[32];
		format_size(options[i].bytes, sizef);
		printf("  [%d] %s (%s)\n", i, options[i].path, sizef);
	}
	
	printf("\n");

	for (;;) {
		char line[DISK_PATH_MAX];
		int n;

		printf("Disk path or number: ");
		n = read_line(0, line, sizeof(line));
		if (n < 0) {
			printf("pinstall: could not read disk path\n");
			return -1;
		}

		trim_line(line);
		if (line[0] == '\0') {
			continue;
		}

		if (all_digits(line)) {
			int index = 0;
			int valid = 1;

			for (const char* p = line; *p; p++) {
				if (index > count) {
					valid = 0;
					break;
				}
				
				index = index * 10 + (*p - '0');
			}

			if (valid && index < count) {
				size_t len = strlen(options[index].path);
				if (len < cap) {
					memcpy(out, options[index].path, len + 1);
					return 0;
				}
			}

			printf("pinstall: no disk %s in the list\n", line);
			continue;
		}

		unsigned long long bytes;
		if (query_disk_size(line, &bytes) != 0) {
			printf("pinstall: %s is not an accessible block device\n", line);
			continue;
		}

		size_t len = strlen(line);
		if (len >= cap) {
			printf("pinstall: path is too long\n");
			continue;
		}

		memcpy(out, line, len + 1);
		return 0;
	}
}

static void report_copied_file(const char* path, size_t size, void* user) {
	char sizef[32];

	(void)user;

	copied_files++;
	format_size((unsigned long long)size, sizef);
	printf("  [%u] %s (%s)\n", (unsigned)copied_files, path, sizef);
}

static void put_le32(uint8_t* out, uint32_t value) {
	out[0] = (uint8_t)(value & 0xFF);
	out[1] = (uint8_t)((value >> 8) & 0xFF);
	out[2] = (uint8_t)((value >> 16) & 0xFF);
	out[3] = (uint8_t)((value >> 24) & 0xFF);
}

static void put_chs(uint8_t* out, uint64_t lba) {
	const uint64_t heads = 255;
	const uint64_t sectors = 63;
	uint64_t cylinder = lba / (heads * sectors);
	uint64_t remainder = lba % (heads * sectors);
	uint32_t head = (uint32_t)(remainder / sectors);
	uint32_t sector = (uint32_t)(remainder % sectors) + 1;

	if (cylinder > 1023) {
		out[0] = 0xFE;
		out[1] = 0xFF;
		out[2] = 0xFF;
		return;
	}

	out[0] = (uint8_t)head;
	out[1] = (uint8_t)(sector | ((cylinder >> 2) & 0xC0));
	out[2] = (uint8_t)cylinder;
}

static int write_exact(int fd, uint64_t offset, const void* data, size_t len) {
	const uint8_t* bytes = data;
	size_t done = 0;

	if (len == 0) {
		return 0;
	}

	if (offset > (uint64_t)INT64_MAX) {
		return -1;
	}

	if (handle_seek(fd, (off_t)offset, SEEK_SET) < 0) {
		return -1;
	}

	while (done < len) {
		size_t chunk = len - done;
		int n;

		if (chunk > 65536) {
			chunk = 65536;
		}

		n = handle_write(fd, bytes + done, chunk);
		if (n <= 0) {
			return -1;
		}

		done += (size_t)n;
	}

	return 0;
}

static uint8_t* load_grubboot(size_t* size_out) {
	dirent_entry_t entry;
	uint8_t* data;
	size_t size;
	size_t done;
	int fd;

	if (stat(GRUBBOOT_PATH, &entry) != 0) {
		printf("pinstall: could not find %s\n", GRUBBOOT_PATH);
		return nullptr;
	}

	if (entry.size <= SECTOR_SIZE) {
		printf("pinstall: %s is too small to be a GRUB boot image\n", GRUBBOOT_PATH);
		return nullptr;
	}

	size = (size_t)entry.size;
	data = malloc(size);
	if (!data) {
		printf("pinstall: could not allocate %u bytes for %s\n", (unsigned)size, GRUBBOOT_PATH);
		return nullptr;
	}

	fd = handle_open(GRUBBOOT_PATH);
	if (fd < 0) {
		printf("pinstall: could not open %s\n", GRUBBOOT_PATH);
		free(data);
		return nullptr;
	}

	done = 0;
	while (done < size) {
		size_t chunk = size - done;
		int n;

		if (chunk > 65536) {
			chunk = 65536;
		}

		n = handle_read(fd, data + done, chunk);
		if (n <= 0) {
			printf("pinstall: could not read %s\n", GRUBBOOT_PATH);
			handle_close(fd);
			free(data);
			return nullptr;
		}

		done += (size_t)n;
	}

	handle_close(fd);

	if (data[MBR_SIGNATURE_OFFSET] != 0x55 || data[MBR_SIGNATURE_OFFSET + 1] != 0xAA) {
		printf("pinstall: %s is not a GRUB boot image\n", GRUBBOOT_PATH);
		printf("pinstall: expected a 512-byte boot sector (ending in 55 AA) followed by core.img\n");
		free(data);
		return nullptr;
	}

	*size_out = size;
	return data;
}

static int write_boot_loader(int fd, uint64_t disk_sectors, const uint8_t* boot, size_t size) {
	const uint8_t* core = boot + SECTOR_SIZE;
	size_t core_len = size - SECTOR_SIZE;
	uint64_t core_sectors;
	uint64_t partition_sectors;
	uint8_t mbr[SECTOR_SIZE];
	uint8_t* entry;

	core_sectors = ((uint64_t)core_len + SECTOR_SIZE - 1) / SECTOR_SIZE;

	if (core_sectors >= PARTITION_START_LBA) {
		printf("pinstall: GRUB core overlaps the partition start at LBA %u\n", PARTITION_START_LBA);
		return -1;
	}

	if (disk_sectors <= PARTITION_START_LBA) {
		printf("pinstall: disk is too small for a partition at LBA %u\n", PARTITION_START_LBA);
		return -1;
	}

	partition_sectors = disk_sectors - PARTITION_START_LBA;
	if (partition_sectors > UINT32_MAX) {
		printf("pinstall: partition is too large for an MBR sector count\n");
		return -1;
	}

	memcpy(mbr, boot, SECTOR_SIZE);
	memset(mbr + MBR_TABLE_OFFSET, 0, MBR_ENTRY_COUNT * MBR_ENTRY_SIZE);

	entry = mbr + MBR_TABLE_OFFSET;
	entry[0] = MBR_STATUS_BOOTABLE;
	put_chs(entry + 1, PARTITION_START_LBA);
	entry[4] = MBR_TYPE_LINUX;
	put_chs(entry + 5, disk_sectors - 1);
	put_le32(entry + 8, PARTITION_START_LBA);
	put_le32(entry + 12, (uint32_t)partition_sectors);

	mbr[MBR_SIGNATURE_OFFSET] = 0x55;
	mbr[MBR_SIGNATURE_OFFSET + 1] = 0xAA;

	printf("pinstall: writing GRUB core image (%u sectors)\n", (unsigned)core_sectors);

	if (write_exact(fd, SECTOR_SIZE, core, core_len) < 0) {
		printf("pinstall: could not write the GRUB core image\n");
		return -1;
	}

	printf("pinstall: writing boot sector and partition table\n");

	if (write_exact(fd, 0, mbr, sizeof(mbr)) < 0) {
		printf("pinstall: could not write the MBR\n");
		return -1;
	}

	printf("pinstall: partition 1: start LBA %u, %u sectors\n", PARTITION_START_LBA, (unsigned)partition_sectors);

	return 0;
}

static int rescan_and_check_partition(void) {
	int pardet_fd = handle_open(PARDET_PATH);
	int rc;

	if (pardet_fd < 0) {
		printf("pinstall: could not open %s\n", PARDET_PATH);
		return -1;
	}

	rc = activate(pardet_fd);
	handle_close(pardet_fd);

	if (rc < 0) {
		printf("pinstall: could not trigger partition rescan\n");
		return -1;
	}

	printf("pinstall: rescanning partitions\n");

	if (panutisysf_nexist(part_path) != 1) {
		printf("pinstall: partition detection failed: %s does not exist\n", part_path);
		return -1;
	}

	{
		int part_fd = handle_open(part_path);
		if (part_fd < 0) {
			printf("pinstall: %s exists but could not be opened\n", part_path);
			return -1;
		}
		
		handle_close(part_fd);
	}

	return 0;
}

static int copy_system_files(void) {
	printf("pinstall: copying /dkr/boot\n");
	if (recursive_copy_ex("/dkr/boot/panuti_kern", "/pinstmnt/boot/panuti_kern", report_copied_file, NULL) != 0) {
		return -1;
	}
	
	if (recursive_copy_ex("/dkr/boot/pint", "/pinstmnt/boot/pint", report_copied_file, NULL) != 0) {
		return -1;
	}
	
	if (recursive_copy_ex("/dkr/boot/grub/grub.cfg", "/pinstmnt/boot/grub/grub.cfg", report_copied_file, NULL) != 0) {
		return -1;
	}
	
	printf("pinstall: copying /dkr/usr\n");
	if (recursive_copy_ex("/dkr/usr", "/pinstmnt/usr", report_copied_file, NULL) != 0) {
		return -1;
	}

	printf("pinstall: copying /dkr/pda\n");
	if (recursive_copy_ex("/dkr/pda", "/pinstmnt/pda", report_copied_file, NULL) != 0) {
		return -1;
	}

	return 0;
}

int main(int argc, char** argv) {
	(void)argc;
	(void)argv;

	printf("PINSTALL - PANUTI INSTALLER\n\n");

	if (prompt_disk_path(disk_path, sizeof(disk_path)) != 0) {
		return -1;
	}

	if (make_partition_path(disk_path, part_path, sizeof(part_path)) != 0) {
		printf("pinstall: disk path is too long\n");
		return -1;
	}

	int devfd = handle_open(disk_path);
	if (devfd < 0) {
		printf("pinstall: could not open %s\n", disk_path);
		return -1;
	}

	blkinfo_t info;
	if (panutisysf_blkinfo(devfd, &info) < 0) {
		handle_close(devfd);
		printf("pinstall: could not query block info on %s\n", disk_path);
		return -1;
	}

	if (info.blksize != SECTOR_SIZE) {
		handle_close(devfd);
		printf("pinstall: unsupported logical sector size (%u bytes)\n", info.blksize);
		return -1;
	}

	unsigned long long blkcap = (unsigned long long)info.blkcount * info.blksize;
	char blkcapf[32];
	format_size(blkcap, blkcapf);

	if (blkcap < 42ULL * 1024 * 1024) {
		handle_close(devfd);
		printf("pinstall: hard disk provided (%s) is smaller than recommended amount of 42MiB\n", blkcapf);
		printf("pinstall: 42MiB is not the hard requirement and is relatively generous\n");
		printf("pinstall: But would you want ~35MiB taken and ~1MiB left?\n");
		return -1;
	}

	size_t grubboot_size = 0;
	uint8_t* grubboot = load_grubboot(&grubboot_size);
	if (!grubboot) {
		handle_close(devfd);
		return -1;
	}

	printf("\nInstalling on: %s\n", disk_path);
	printf("Partition: %s\n", part_path);
	printf("Disk size: %s\n\n", blkcapf);
	printf("WARNING: ALL DATA WILL BE ERASED\n\n");
	printf("Type \"install\" to continue: ");

	char confirm[32];

	int n = read_line(0, confirm, sizeof(confirm));
	if (n < 0) {
		free(grubboot);
		handle_close(devfd);
		printf("pinstall: could not read confirmation\n");
		return -1;
	}

	trim_line(confirm);

	if (strcmp(confirm, "install") != 0) {
		free(grubboot);
		handle_close(devfd);
		return 0;
	}

	if (write_boot_loader(devfd, info.blkcount, grubboot, grubboot_size) < 0) {
		free(grubboot);
		handle_close(devfd);
		return -1;
	}

	free(grubboot);
	handle_close(devfd);

	if (rescan_and_check_partition() < 0) {
		return -1;
	}

	char* ffsargs[] = {
		FFSEXT2_PATH,
		"-b",
		"4096",
		part_path,
		NULL
	};
	
	printf("pinstall: formatting %s\n", part_path);

	int ffspid = procreate(
		FFSEXT2_PATH,
		ffsargs, 4,
		nullptr, 0,
		nullptr, 0
	);

	if (ffspid < 0) {
		printf("pinstall: could not procreate ffs-ext2\n");
		return -1;
	}

	int ffsec = 0;
	if (wait(ffspid, &ffsec) != 0) {
		printf("pinstall: could not wait on ffs-ext2\n");
		return -1;
	}

	if (ffsec != 0) {
		printf("pinstall: ffs-ext2 failed with status %d\n", ffsec);
		return -1;
	}

	printf("pinstall: filesystem created\n");
	printf("pinstall: mounting %s on /pinstmnt\n", part_path);

	mkdir("/pinstmnt");
	if (mount("/pinstmnt", "ext2", part_path) < 0) {
		printf("pinstall: could not mount %s\n", part_path);
		return -1;
	}

	printf("pinstall: copying system files to /pinstmnt\n");

	if (copy_system_files() != 0) {
		unmount("/pinstmnt");
		printf("pinstall: could not copy system to disk\n");
		return -1;
	}

	printf("pinstall: copied %u files\n", (unsigned)copied_files);
	printf("pinstall: removing installer from the target\n");

	if (panutisysf_unlink("/pinstmnt/usr/bin/pinstall") != 0) {
		unmount("/pinstmnt");
		printf("pinstall: could not unlink pinstall from disk\n");
		return -1;
	}

	unmount("/pinstmnt");

	printf("\nPINSTALL: INSTALLATION SUCCESFUL\n\n");
	printf("Now you can:\n");
	printf("  1. remove the CD\n");
	printf("  2. and reboot\n\n");
	printf("you can now proceed\n");
	
	return 0;
}
