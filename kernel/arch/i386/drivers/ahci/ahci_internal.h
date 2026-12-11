/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _DRIVERS_AHCI_AHCI_INTERNAL_H
#define _DRIVERS_AHCI_AHCI_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <kernel/sched/wait.h>

#define AHCI_CMD_HDR_ATAPI (1u << 5)
#define AHCI_CMD_HDR_PRDTL_SHIFT 16

#define AHCI_CMD_LIST_OFF 0x000
#define AHCI_FIS_OFF 0x400
#define AHCI_CMD_TABLE_OFF 0x500
#define AHCI_PRDT_MAX 168

typedef struct ahci_h2d_fis {
	uint8_t fis_type;
	uint8_t flags;
	uint8_t command;
	uint8_t feature_low;
	uint8_t lba0;
	uint8_t lba1;
	uint8_t lba2;
	uint8_t device;
	uint8_t lba3;
	uint8_t lba4;
	uint8_t lba5;
	uint8_t feature_high;
	uint8_t count_low;
	uint8_t count_high;
	uint8_t icc;
	uint8_t control;
	uint8_t reserved[4];
} __attribute__((packed)) ahci_h2d_fis_t;

typedef struct ahci_prdt_entry {
	uint32_t dba;
	uint32_t dbau;
	uint32_t reserved;
	uint32_t dbc;
} __attribute__((packed)) ahci_prdt_entry_t;

typedef struct ahci_cmd_header {
	uint32_t dw0;
	uint32_t prdbc;
	uint32_t ctba;
	uint32_t ctbau;
	uint32_t reserved[4];
} __attribute__((packed)) ahci_cmd_header_t;

typedef struct ahci_cmd_table {
	ahci_h2d_fis_t cfis;
	uint8_t cfis_pad[0x40 - sizeof(ahci_h2d_fis_t)];
	uint8_t acmd[0x10];
	uint8_t reserved[0x30];
	ahci_prdt_entry_t prdt[AHCI_PRDT_MAX];
} __attribute__((packed)) ahci_cmd_table_t;

typedef struct ahci_port {
	volatile uint32_t* regs;
	uint8_t* dma_page;
	uint32_t dma_page_phys;
	void* bounce;
	uint32_t bounce_phys;
	uint32_t sector_size;
	uint64_t block_count;
	bool has_flush;
	bool volatile_write_cache;
	uint8_t port_index;
	bool locked;
	wait_queue_t lock_waiters;
	wait_queue_t irq_waiters;
	volatile bool irq_done;
	volatile bool irq_error;
	volatile uint32_t irq_is;
} ahci_port_t;

int ahci_issue(ahci_port_t* port);
int ahci_build_prdt(ahci_cmd_table_t* table, void* buf, size_t bytes);
void ahci_build_fis(ahci_h2d_fis_t* fis, uint8_t command, uint64_t lba, size_t sectors);
int ahci_identify(ahci_port_t* port, uint8_t command);
void ahci_port_acquire(ahci_port_t* port);
void ahci_port_release(ahci_port_t* port);
bool ahci_atapi_attach(ahci_port_t* port, unsigned index);

#endif
