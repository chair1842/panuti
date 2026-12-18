/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "ahci_internal.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <kernel/block/block.h>
#include <kernel/handle/registry.h>
#include <kernel/klog.h>
#include <kernel/memman/layout.h>

#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_CMD_PACKET 0xA0

#define ATAPI_PACKET_FEATURE_DMA 0x01
#define ATAPI_DEFAULT_SECTOR_SIZE 2048
#define ATAPI_MAX_TRANSFER 0xFFFF
#define ATAPI_MAX_CDROMS 128

#define SCSI_READ_CAPACITY 0x25
#define SCSI_READ10 0x28

static int ahci_atapi_packet(ahci_port_t* port, const uint8_t* cdb, size_t cdb_len, void* buf, size_t bytes) {
	ahci_cmd_header_t* header = (ahci_cmd_header_t*)(port->dma_page + AHCI_CMD_LIST_OFF);
	ahci_cmd_table_t* table = (ahci_cmd_table_t*)(port->dma_page + AHCI_CMD_TABLE_OFF);

	memset(header, 0, sizeof(*header));
	memset(&table->cfis, 0, sizeof(table->cfis));
	memset(table->acmd, 0, sizeof(table->acmd));

	int prdtl = 0;
	if (bytes > 0) {
		prdtl = ahci_build_prdt(table, buf, bytes);
		if (prdtl < 0) {
			return -1;
		}
	}

	if (cdb_len > sizeof(table->acmd)) {
		cdb_len = sizeof(table->acmd);
	}
	memcpy(table->acmd, cdb, cdb_len);

	ahci_build_fis(&table->cfis, ATA_CMD_PACKET, 0, 0);

	table->cfis.feature_low = ATAPI_PACKET_FEATURE_DMA;

	uint16_t limit = bytes > ATAPI_MAX_TRANSFER ? ATAPI_MAX_TRANSFER : (uint16_t)bytes;
	table->cfis.lba1 = (uint8_t)(limit & 0xFF);
	table->cfis.lba2 = (uint8_t)(limit >> 8);

	header->dw0 = 5u | AHCI_CMD_HDR_ATAPI | ((uint32_t)prdtl << AHCI_CMD_HDR_PRDTL_SHIFT);
	header->ctba = port->dma_page_phys + AHCI_CMD_TABLE_OFF;
	header->ctbau = 0;

	return ahci_issue(port);
}

static int ahci_atapi_read_capacity(ahci_port_t* port) {
	uint8_t cdb[12] = { SCSI_READ_CAPACITY };
	uint8_t* res = (uint8_t*)port->bounce;

	memset(res, 0, 8);

	if (ahci_atapi_packet(port, cdb, sizeof(cdb), res, 8) != 0) {
		return -1;
	}

	uint32_t last_lba = ((uint32_t)res[0] << 24) |
		((uint32_t)res[1] << 16) |
		((uint32_t)res[2] << 8) |
		(uint32_t)res[3];
	
	uint32_t block_size = ((uint32_t)res[4] << 24) |
		((uint32_t)res[5] << 16) |
		((uint32_t)res[6] << 8) |
		(uint32_t)res[7];

	if (block_size != 512 && block_size != 1024 && block_size != 2048 && block_size != 4096) {
		block_size = ATAPI_DEFAULT_SECTOR_SIZE;
	}

	port->sector_size = block_size;
	port->block_count = (uint64_t)last_lba + 1;
	return 0;
}

static int ahci_atapi_read(void* impl, uint64_t block, void* buf, size_t count) {
	ahci_port_t* port = (ahci_port_t*)impl;

	if (count == 0) {
		return BLOCK_OK;
	}

	if (block > port->block_count || count > port->block_count - block) {
		return BLOCK_ERR_INVAL;
	}

	size_t chunk_limit = ATAPI_MAX_TRANSFER / port->sector_size;
	size_t prdt_limit = ((size_t)(AHCI_PRDT_MAX - 2) * PAGE_SIZE) / port->sector_size;

	if (chunk_limit > prdt_limit) {
		chunk_limit = prdt_limit;
	}

	if (chunk_limit == 0) {
		chunk_limit = 1;
	}

	ahci_port_acquire(port);

	int rc = BLOCK_OK;
	size_t done = 0;

	while (done < count) {
		size_t chunk = count - done;
		if (chunk > chunk_limit) {
			chunk = chunk_limit;
		}

		uint64_t lba = block + done;
		uint8_t cdb[12] = { 0 };

		cdb[0] = SCSI_READ10;
		cdb[2] = (uint8_t)((lba >> 24) & 0xFF);
		cdb[3] = (uint8_t)((lba >> 16) & 0xFF);
		cdb[4] = (uint8_t)((lba >> 8) & 0xFF);
		cdb[5] = (uint8_t)(lba & 0xFF);
		cdb[7] = (uint8_t)((chunk >> 8) & 0xFF);
		cdb[8] = (uint8_t)(chunk & 0xFF);

		void* chunk_buf = (uint8_t*)buf + done * port->sector_size;

		if (ahci_atapi_packet(port, cdb, sizeof(cdb), chunk_buf, chunk * port->sector_size) != 0) {
			rc = BLOCK_ERR_IO;
			break;
		}

		done += chunk;
	}

	ahci_port_release(port);
	return rc;
}

static int ahci_atapi_write(void* impl, uint64_t block, const void* buf, size_t count) {
	(void)impl;
	(void)block;
	(void)buf;
	(void)count;

	return BLOCK_ERR_IO;
}

static uint64_t ahci_atapi_count(void* impl) {
	return ((ahci_port_t*)impl)->block_count;
}

static const block_ops_t ahci_atapi_ops = {
	.read = ahci_atapi_read,
	.write = ahci_atapi_write,
	.count = ahci_atapi_count,
};

static bool ahci_atapi_format_path(char* buf, size_t cap, int num) {
	static const char prefix[] = "/dvc/cdrom/";
	size_t plen = sizeof(prefix) - 1;
	char digits[12];
	int n = 0;

	if (num < 0) {
		return false;
	}

	if (num == 0) {
		digits[n++] = '0';
	} else {
		while (num > 0) {
			digits[n++] = (char)('0' + num % 10);
			num /= 10;
		}
	}

	if (plen + (size_t)n + 1 > cap) {
		return false;
	}

	memcpy(buf, prefix, plen);
	for (int i = 0; i < n; i++) {
		buf[plen + i] = digits[n - 1 - i];
	}
	buf[plen + n] = '\0';

	return true;
}

static int ahci_atapi_free_slot(char* path, size_t cap) {
	for (int num = 0; num < ATAPI_MAX_CDROMS; num++) {
		if (!ahci_atapi_format_path(path, cap, num)) {
			return -1;
		}

		if (!registry_find(path)) {
			return num;
		}
	}

	return -1;
}

bool ahci_atapi_attach(ahci_port_t* port, unsigned index) {
	if (ahci_identify(port, ATA_CMD_IDENTIFY_PACKET) != 0) {
		klog(KLOG_WARN, "ahci: port %u IDENTIFY PACKET failed\n", index);
		return false;
	}

	if (ahci_atapi_read_capacity(port) != 0 || port->block_count == 0) {
		klog(KLOG_WARN, "ahci: port %u READ CAPACITY failed\n", index);
		return false;
	}

	char path[32];
	if (ahci_atapi_free_slot(path, sizeof(path)) < 0) {
		klog(KLOG_WARN, "ahci: port %u has no free cdrom slot\n", index);
		return false;
	}

	if (!block_register(path, &ahci_atapi_ops, port, port->sector_size, port->block_count)) {
		klog(KLOG_WARN, "ahci: cannot register %s\n", path);
		return false;
	}

	klog(
		KLOG_INFO,
		"ahci: port %u: %s (ATAPI), %llu sectors x %u bytes\n",
		index, path, (unsigned long long)port->block_count, port->sector_size
	);

	return true;
}
