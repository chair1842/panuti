/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <kernel/ahci/ahci.h>
#include <kernel/block/block.h>
#include <kernel/irq.h>
#include <kernel/klog.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/memman/slab.h>
#include <kernel/memman/vmalloc.h>
#include <kernel/pardet.h>
#include <kernel/pci.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <kernel/timer.h>
#include "../../intpt/handlers/main.h"

#define AHCI_PCI_CLASS_STORAGE 0x01
#define AHCI_PCI_SUBCLASS_SATA 0x06
#define AHCI_PCI_PROGIF_AHCI 0x01

#define AHCI_PCI_REG_COMMAND 0x04
#define AHCI_PCI_REG_BAR5 0x24

#define AHCI_PCI_CMD_MEMORY_SPACE 0x0002
#define AHCI_PCI_CMD_BUS_MASTER 0x0004

#define AHCI_ABAR_MASK 0xFFFFF000u

#define AHCI_CAP 0x00
#define AHCI_GHC 0x04
#define AHCI_IS 0x08
#define AHCI_PI 0x0C
#define AHCI_CAP2 0x24
#define AHCI_BOHC 0x28

#define AHCI_GHC_AE (1u << 31)
#define AHCI_GHC_IE (1u << 1)

#define AHCI_CAP2_BOH (1u << 0)
#define AHCI_BOHC_BOS (1u << 0)
#define AHCI_BOHC_OOS (1u << 1)

#define AHCI_PORT_BASE 0x100
#define AHCI_PORT_STRIDE 0x80

#define AHCI_PX_CLB 0x00
#define AHCI_PX_CLBU 0x04
#define AHCI_PX_FB 0x08
#define AHCI_PX_FBU 0x0C
#define AHCI_PX_IS 0x10
#define AHCI_PX_IE 0x14
#define AHCI_PX_CMD 0x18
#define AHCI_PX_TFD 0x20
#define AHCI_PX_SIG 0x24
#define AHCI_PX_SSTS 0x28
#define AHCI_PX_SCTL 0x2C
#define AHCI_PX_SERR 0x30
#define AHCI_PX_SACT 0x34
#define AHCI_PX_CI 0x38
#define AHCI_PX_SNTF 0x3C
#define AHCI_PX_FBS 0x40

#define AHCI_PX_CMD_ST (1u << 0)
#define AHCI_PX_CMD_FRE (1u << 4)
#define AHCI_PX_CMD_FR (1u << 14)
#define AHCI_PX_CMD_CR (1u << 15)

#define AHCI_PX_TFD_ERR (1u << 0)
#define AHCI_PX_TFD_DRQ (1u << 3)
#define AHCI_PX_TFD_BSY (1u << 7)

#define AHCI_PX_IS_DHRS (1u << 0)
#define AHCI_PX_IS_INFS (1u << 26)
#define AHCI_PX_IS_IFS (1u << 27)
#define AHCI_PX_IS_HBDS (1u << 28)
#define AHCI_PX_IS_HBFS (1u << 29)
#define AHCI_PX_IS_TFES (1u << 30)

#define AHCI_PX_IS_ERRORS (AHCI_PX_IS_INFS | AHCI_PX_IS_IFS | AHCI_PX_IS_HBDS | AHCI_PX_IS_HBFS | AHCI_PX_IS_TFES)

#define AHCI_PX_IS_COMPLETION (AHCI_PX_IS_DHRS | AHCI_PX_IS_ERRORS)
#define AHCI_PX_IE_MASK AHCI_PX_IS_COMPLETION

#define AHCI_SSTS_DET_MASK 0x0Fu
#define AHCI_SSTS_DET_PRESENT 3u

#define AHCI_SIG_ATA 0x00000101u
#define AHCI_SIG_ATAPI 0xEB140101u

#define AHCI_FIS_TYPE_H2D 0x27
#define AHCI_FIS_H2D_C (1u << 7)

#define AHCI_CMD_HDR_ATAPI (1u << 5)
#define AHCI_CMD_HDR_W (1u << 6)
#define AHCI_CMD_HDR_PRDTL_SHIFT 16

#define ATA_CMD_IDENTIFY 0xEC
#define ATA_CMD_READ_DMA_EXT 0x25
#define ATA_CMD_WRITE_DMA_EXT 0x35
#define ATA_CMD_FLUSH_CACHE_EXT 0xEA
#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_CMD_PACKET 0xA0

#define ATAPI_PACKET_FEATURE_DMA 0x01
#define ATAPI_DEFAULT_SECTOR_SIZE 2048
#define ATAPI_MAX_TRANSFER 0xFFFF

#define SCSI_READ_CAPACITY 0x25
#define SCSI_READ10 0x28

#define AHCI_CMD_LIST_OFF 0x000
#define AHCI_FIS_OFF 0x400
#define AHCI_CMD_TABLE_OFF 0x500
#define AHCI_CMD_TABLE_HEADER_SIZE 0x80
#define AHCI_PRDT_MAX 168

#define AHCI_TIMEOUT_TICKS 3000
#define AHCI_BOHC_TIMEOUT_TICKS 200

#define AHCI_MAX_CHUNK_SECTORS 256

#define ATA_MAX_LBA28 0x0FFFFFFFULL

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
	bool is_atapi;
	uint8_t port_index;
	bool locked;
	wait_queue_t lock_waiters;
	wait_queue_t irq_waiters;
	volatile bool irq_done;
	volatile bool irq_error;
	volatile uint32_t irq_is;
} ahci_port_t;

#define AHCI_MAX_PORTS 32

static ahci_port_t* ahci_ports[AHCI_MAX_PORTS];
static bool ahci_irq_enabled;
static uint8_t ahci_irq_vector;

static int next_sata_disk;
static int next_cdrom_number;

static inline uint32_t hba_read(volatile uint32_t* hba, uint32_t offset) {
	return hba[offset / 4];
}

static inline void hba_write(volatile uint32_t* hba, uint32_t offset, uint32_t value) {
	hba[offset / 4] = value;
}

static inline uint32_t port_read(ahci_port_t* port, uint32_t offset) {
	return port->regs[offset / 4];
}

static inline void port_write(ahci_port_t* port, uint32_t offset, uint32_t value) {
	port->regs[offset / 4] = value;
}

static bool ahci_timed_out(uint32_t deadline) {
	return (int32_t)((uint32_t)timer_get_ticks() - deadline) >= 0;
}

static void ahci_irq_handler(registers_t* regs) {
	(void)regs;

	bool woke = false;

	for (unsigned i = 0; i < AHCI_MAX_PORTS; i++) {
		ahci_port_t* port = ahci_ports[i];

		if (!port) {
			continue;
		}

		uint32_t is = port_read(port, AHCI_PX_IS);
		if (is == 0) {
			continue;
		}

		port_write(port, AHCI_PX_IS, is);

		if (is & AHCI_PX_IS_COMPLETION) {
			port->irq_is = is;
			port->irq_error = (is & AHCI_PX_IS_ERRORS) != 0;
			port->irq_done = true;

			wait_queue_wake_all(&port->irq_waiters);
			woke = true;
		}
	}

	if (woke) {
		sched_schedule();
	}
}

typedef struct {
	char* buf;
	size_t cap;
	size_t len;
} ahci_sink_t;

static void ahci_putchar(char c, void* extra) {
	ahci_sink_t* sink = (ahci_sink_t*)extra;

	if (sink->len + 1 < sink->cap) {
		sink->buf[sink->len] = c;
		sink->len++;
		sink->buf[sink->len] = '\0';
	}
}

static void ahci_format(char* buf, size_t cap, const char* fmt, ...) {
	ahci_sink_t sink = { buf, cap, 0 };

	if (cap == 0) {
		return;
	}

	buf[0] = '\0';

	va_list ap;
	va_start(ap, fmt);
	vfctprintf(ahci_putchar, &sink, fmt, ap);
	va_end(ap);
}

static int ahci_wait_clear(ahci_port_t* port, uint32_t reg, uint32_t mask, uint32_t ticks) {
	uint32_t deadline = (uint32_t)timer_get_ticks() + ticks;

	while (port_read(port, reg) & mask) {
		if (ahci_timed_out(deadline)) {
			return -1;
		}
	}

	return 0;
}

static void ahci_port_stop(ahci_port_t* port) {
	uint32_t cmd = port_read(port, AHCI_PX_CMD);

	cmd &= ~AHCI_PX_CMD_ST;
	port_write(port, AHCI_PX_CMD, cmd);
	ahci_wait_clear(port, AHCI_PX_CMD, AHCI_PX_CMD_CR, AHCI_TIMEOUT_TICKS);

	cmd = port_read(port, AHCI_PX_CMD);
	cmd &= ~AHCI_PX_CMD_FRE;
	port_write(port, AHCI_PX_CMD, cmd);
	ahci_wait_clear(port, AHCI_PX_CMD, AHCI_PX_CMD_FR, AHCI_TIMEOUT_TICKS);
}

static void ahci_bios_handoff(volatile uint32_t* hba) {
	uint32_t bohc = hba_read(hba, AHCI_BOHC);

	if (!(bohc & AHCI_BOHC_BOS)) {
		return;
	}

	hba_write(hba, AHCI_BOHC, bohc | AHCI_BOHC_OOS);

	uint32_t deadline = (uint32_t)timer_get_ticks() + AHCI_BOHC_TIMEOUT_TICKS;
	while (hba_read(hba, AHCI_BOHC) & AHCI_BOHC_BOS) {
		if (ahci_timed_out(deadline)) {
			klog(KLOG_WARN, "ahci: BIOS still owns the controller, continuing anyway\n");
			return;
		}
	}

	bohc = hba_read(hba, AHCI_BOHC);
	hba_write(hba, AHCI_BOHC, bohc & ~AHCI_BOHC_OOS);
}

static int ahci_controller_init(volatile uint32_t* hba) {
	uint32_t ghc = hba_read(hba, AHCI_GHC);

	hba_write(hba, AHCI_GHC, ghc | AHCI_GHC_AE);

	uint32_t cap2 = hba_read(hba, AHCI_CAP2);
	if (cap2 & AHCI_CAP2_BOH) {
		ahci_bios_handoff(hba);
	}

	return 0;
}

static int ahci_pci_setup(volatile uint32_t** out_hba, uint8_t* out_irq) {
	pci_device_info_t dev;

	if (!pci_find_class(AHCI_PCI_CLASS_STORAGE, AHCI_PCI_SUBCLASS_SATA, &dev)) {
		klog(KLOG_WARN, "ahci: no SATA controller found\n");
		return -1;
	}

	if (dev.prog_if != AHCI_PCI_PROGIF_AHCI) {
		klog(
			KLOG_WARN,
			"ahci: %02x:%02x.%x is SATA but not AHCI (prog-if 0x%02x)\n",
			dev.bus, dev.device, dev.function, dev.prog_if
		);
		
		return -1;
	}

	uint32_t bar5 = pci_cfg_read32(dev.bus, dev.device, dev.function, AHCI_PCI_REG_BAR5);
	if (bar5 & 1u) {
		klog(KLOG_WARN, "ahci: BAR5 0x%08x is an I/O BAR, not memory mapped\n", bar5);
		return -1;
	}

	uint32_t abar = bar5 & AHCI_ABAR_MASK;
	if (abar == 0) {
		klog(KLOG_WARN, "ahci: BAR5 0x%08x is not assigned\n", bar5);
		return -1;
	}

	uint16_t command = pci_cfg_read16(dev.bus, dev.device, dev.function, AHCI_PCI_REG_COMMAND);
	uint16_t enabled = command | AHCI_PCI_CMD_MEMORY_SPACE | AHCI_PCI_CMD_BUS_MASTER;

	if (enabled != command) {
		pci_cfg_write16(dev.bus, dev.device, dev.function, AHCI_PCI_REG_COMMAND, enabled);
	}

	for (uint32_t i = 0; i < 2; i++) {
		if (
			memman_map(
				AHCI_MAP_BASE + i * PAGE_SIZE,
				abar + i * PAGE_SIZE, MEMMAN_PRESENT | MEMMAN_RW | MEMMAN_CACHE_DISABLE
			) != 0
		) {
			for (uint32_t j = 0; j < i; j++) {
				memman_unmap(AHCI_MAP_BASE + j * PAGE_SIZE);
			}

			klog(KLOG_WARN, "ahci: cannot map BAR5 at 0x%x\n", abar);
			return -1;
		}
	}

	*out_hba = (volatile uint32_t*)(uintptr_t)AHCI_MAP_BASE;
	if (out_irq) {
		*out_irq = dev.irq_line;
	}

	klog(
		KLOG_INFO,
		"ahci: %02x:%02x.%x, BAR5 0x%x, command 0x%x -> 0x%x\n",
		dev.bus, dev.device, dev.function, abar, command,
		pci_cfg_read16(dev.bus, dev.device, dev.function, AHCI_PCI_REG_COMMAND)
	);

	return 0;
}

static void ahci_port_acquire(ahci_port_t* port) {
	task_t* self = sched_current();
	uint32_t flags = irq_save_disable();

	if (!port->locked) {
		port->locked = true;
		irq_restore(flags);
		return;
	}

	if (!self) {
		while (port->locked) {
			irq_restore(flags);
			__asm__ __volatile__("hlt");
			flags = irq_save_disable();
		}

		port->locked = true;
		irq_restore(flags);
		return;
	}

	wait_entry_t entry;
	wait_entry_init(&entry, self);
	wait_queue_add(&port->lock_waiters, &entry);

	while (port->locked) {
		task_block(self);

		irq_restore(flags);
		flags = irq_save_disable();
	}

	wait_queue_remove(&port->lock_waiters, &entry);
	port->locked = true;
	irq_restore(flags);
}

static void ahci_port_release(ahci_port_t* port) {
	uint32_t flags = irq_save_disable();

	port->locked = false;
	wait_queue_wake_one(&port->lock_waiters);

	irq_restore(flags);
}

static int ahci_issue(ahci_port_t* port) {
	uint32_t flags = irq_save_disable();

	port->irq_done = false;
	port->irq_error = false;
	port->irq_is = 0;

	port_write(port, AHCI_PX_IS, 0xFFFFFFFFu);
	port_write(port, AHCI_PX_SERR, 0xFFFFFFFFu);
	port_write(port, AHCI_PX_CI, 1u);

	irq_restore(flags);

	uint32_t deadline = (uint32_t)timer_get_ticks() + AHCI_TIMEOUT_TICKS;
	task_t* self = sched_current();

	if (self && ahci_irq_enabled) {
		wait_entry_t entry;
		wait_entry_init(&entry, self);
		wait_queue_add(&port->irq_waiters, &entry);

		flags = irq_save_disable();

		self->wake_at = (int64_t)deadline;

		while (!port->irq_done && !ahci_timed_out(deadline)) {
			task_block(self);
		}

		self->wake_at = 0;
		wait_queue_remove(&port->irq_waiters, &entry);
		irq_restore(flags);

		if (!port->irq_done) {
			klog(
				KLOG_WARN,
				"ahci: port %u command timed out: CI 0x%x IS 0x%x\n",
				port->port_index, port_read(port, AHCI_PX_CI),
				port_read(port, AHCI_PX_IS)
			);
			
			return -1;
		}

		if (port->irq_error) {
			klog(
				KLOG_WARN,
				"ahci: port %u command failed: IS 0x%x TFD 0x%x SERR 0x%x\n",
				port->port_index, port->irq_is, port_read(port, AHCI_PX_TFD),
				port_read(port, AHCI_PX_SERR)
			);
			
			return -1;
		}

		if (port_read(port, AHCI_PX_TFD) & AHCI_PX_TFD_ERR) {
			klog(
				KLOG_WARN,
				"ahci: port %u task file error: TFD 0x%x SERR 0x%x\n",
				port->port_index, port_read(port, AHCI_PX_TFD),
				port_read(port, AHCI_PX_SERR)
			);
			
			return -1;
		}

		return 0;
	}

	for (;;) {
		uint32_t ci = port_read(port, AHCI_PX_CI);
		uint32_t is = port_read(port, AHCI_PX_IS);

		if ((is & AHCI_PX_IS_ERRORS) || port->irq_error) {
			port_write(port, AHCI_PX_IS, 0xFFFFFFFFu);
			klog(
				KLOG_WARN,
				"ahci: port %u command failed: IS 0x%x TFD 0x%x SERR 0x%x\n",
				port->port_index, is, port_read(port, AHCI_PX_TFD),
				port_read(port, AHCI_PX_SERR)
			);
			
			return -1;
		}

		if (!(ci & 1u)) {
			port_write(port, AHCI_PX_IS, is);
			if (port_read(port, AHCI_PX_TFD) & AHCI_PX_TFD_ERR) {
				klog(
					KLOG_WARN,
					"ahci: port %u task file error: TFD 0x%x SERR 0x%x\n",
					port->port_index, port_read(port, AHCI_PX_TFD),
					port_read(port, AHCI_PX_SERR)
				);
				return -1;
			}

			return 0;
		}

		if (ahci_timed_out(deadline)) {
			klog(KLOG_WARN, "ahci: port %u command timed out: CI 0x%x IS 0x%x\n", port->port_index, ci, is);
			return -1;
		}
	}
}

static int ahci_build_prdt(ahci_cmd_table_t* table, void* buf, size_t bytes) {
	uintptr_t virt = (uintptr_t)buf;
	size_t left = bytes;
	unsigned entries = 0;

	while (left > 0) {
		if (entries >= AHCI_PRDT_MAX) {
			return -1;
		}

		uint32_t page = (uint32_t)(virt & ~(uintptr_t)(PAGE_SIZE - 1u));
		uint32_t offset = (uint32_t)(virt & (uintptr_t)(PAGE_SIZE - 1u));
		uint32_t phys = memman_get_phys(page);

		if (phys == 0) {
			return -1;
		}

		size_t len = PAGE_SIZE - offset;
		if (len > left) {
			len = left;
		}

		table->prdt[entries].dba = phys + offset;
		table->prdt[entries].dbau = 0;
		table->prdt[entries].reserved = 0;
		table->prdt[entries].dbc = (uint32_t)(len - 1);

		entries++;
		virt += len;
		left -= len;
	}

	return (int)entries;
}

static void ahci_build_fis(ahci_h2d_fis_t* fis, uint8_t command, uint64_t lba, size_t sectors) {
	memset(fis, 0, sizeof(*fis));

	fis->fis_type = AHCI_FIS_TYPE_H2D;
	fis->flags = AHCI_FIS_H2D_C;
	fis->command = command;
	fis->device = 0x40;

	fis->lba0 = (uint8_t)(lba & 0xFF);
	fis->lba1 = (uint8_t)((lba >> 8) & 0xFF);
	fis->lba2 = (uint8_t)((lba >> 16) & 0xFF);
	fis->lba3 = (uint8_t)((lba >> 24) & 0xFF);
	fis->lba4 = (uint8_t)((lba >> 32) & 0xFF);
	fis->lba5 = (uint8_t)((lba >> 40) & 0xFF);

	fis->count_low = (uint8_t)(sectors & 0xFF);
	fis->count_high = (uint8_t)((sectors >> 8) & 0xFF);
}

static int ahci_xfer_chunk(ahci_port_t* port, uint64_t lba, void* buf, size_t sectors, bool write) {
	ahci_cmd_header_t* header = (ahci_cmd_header_t*)(port->dma_page + AHCI_CMD_LIST_OFF);
	ahci_cmd_table_t* table = (ahci_cmd_table_t*)(port->dma_page + AHCI_CMD_TABLE_OFF);
	size_t bytes = sectors * port->sector_size;

	memset(header, 0, sizeof(*header));
	memset(table, 0, sizeof(*table));

	int prdtl = ahci_build_prdt(table, buf, bytes);
	if (prdtl < 0) {
		return -1;
	}

	ahci_build_fis(&table->cfis, write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT, lba, sectors);

	header->dw0 = 5u | ((uint32_t)prdtl << AHCI_CMD_HDR_PRDTL_SHIFT) | (write ? AHCI_CMD_HDR_W : 0);
	header->ctba = port->dma_page_phys + AHCI_CMD_TABLE_OFF;
	header->ctbau = 0;

	return ahci_issue(port);
}

static int ahci_flush_cache(ahci_port_t* port) {
	ahci_cmd_header_t* header = (ahci_cmd_header_t*)(port->dma_page + AHCI_CMD_LIST_OFF);
	ahci_cmd_table_t* table = (ahci_cmd_table_t*)(port->dma_page + AHCI_CMD_TABLE_OFF);

	memset(header, 0, sizeof(*header));
	memset(table, 0, sizeof(*table));

	ahci_build_fis(&table->cfis, ATA_CMD_FLUSH_CACHE_EXT, 0, 0);

	header->dw0 = 5u;
	header->ctba = port->dma_page_phys + AHCI_CMD_TABLE_OFF;
	header->ctbau = 0;

	return ahci_issue(port);
}

static int ahci_identify(ahci_port_t* port, uint8_t command) {
	ahci_cmd_header_t* header = (ahci_cmd_header_t*)(port->dma_page + AHCI_CMD_LIST_OFF);
	ahci_cmd_table_t* table = (ahci_cmd_table_t*)(port->dma_page + AHCI_CMD_TABLE_OFF);

	memset(header, 0, sizeof(*header));
	memset(table, 0, sizeof(*table));
	memset(port->bounce, 0, PAGE_SIZE);

	ahci_build_fis(&table->cfis, command, 0, 0);

	table->prdt[0].dba = port->bounce_phys;
	table->prdt[0].dbau = 0;
	table->prdt[0].reserved = 0;
	table->prdt[0].dbc = 512 - 1;

	header->dw0 = 5u | (1u << AHCI_CMD_HDR_PRDTL_SHIFT);
	header->ctba = port->dma_page_phys + AHCI_CMD_TABLE_OFF;
	header->ctbau = 0;

	return ahci_issue(port);
}

static bool ahci_apply_identify(ahci_port_t* port, const uint16_t* words) {
	uint64_t sectors = (uint32_t)words[60] | ((uint32_t)words[61] << 16);

	if (sectors > ATA_MAX_LBA28) {
		sectors = ATA_MAX_LBA28;
	}

	bool lba48 = (words[49] & 0x0200) != 0;

	if (lba48) {
		uint64_t total = (uint64_t)words[100] | ((uint64_t)words[101] << 16) |
			((uint64_t)words[102] << 32) | ((uint64_t)words[103] << 48);

		if (total != 0 && total != 0x0000FFFFFFFFFFFFULL && total >= sectors) {
			sectors = total;
		}
	}

	uint32_t sector_size = (uint32_t)words[106] | ((uint32_t)words[107] << 16);
	if (sector_size != 512 && sector_size != 1024 &&
	    sector_size != 2048 && sector_size != 4096) {
		sector_size = 512;
	}

	port->sector_size = sector_size;
	port->block_count = sectors;
	port->volatile_write_cache = (words[83] & 0x0400) != 0;
	port->has_flush = (words[83] & 0x1000) != 0;

	return sectors != 0;
}

static int ahci_atapi_packet(ahci_port_t* port, const uint8_t* cdb, size_t cdb_len, void* buf, size_t bytes) {
	ahci_cmd_header_t* header = (ahci_cmd_header_t*)(port->dma_page + AHCI_CMD_LIST_OFF);
	ahci_cmd_table_t* table = (ahci_cmd_table_t*)(port->dma_page + AHCI_CMD_TABLE_OFF);

	memset(header, 0, sizeof(*header));
	memset(table, 0, sizeof(*table));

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

	// DMA packet protocol, with the byte-count limit registers filled in
	// the way real ATAPI devices expect.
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

	uint32_t last_lba = ((uint32_t)res[0] << 24) | ((uint32_t)res[1] << 16) |
		((uint32_t)res[2] << 8) | (uint32_t)res[3];
	uint32_t block_size = ((uint32_t)res[4] << 24) | ((uint32_t)res[5] << 16) |
		((uint32_t)res[6] << 8) | (uint32_t)res[7];

	if (block_size != 512 && block_size != 1024 && block_size != 2048 && block_size != 4096) {
		block_size = ATAPI_DEFAULT_SECTOR_SIZE;
	}

	port->sector_size = block_size;
	port->block_count = (uint64_t)last_lba + 1;
	return 0;
}

static int ahci_port_start(ahci_port_t* port) {
	ahci_port_stop(port);

	memset(port->dma_page, 0, PAGE_SIZE);

	port_write(port, AHCI_PX_CLB, port->dma_page_phys);
	port_write(port, AHCI_PX_CLBU, 0);
	port_write(port, AHCI_PX_FB, port->dma_page_phys + AHCI_FIS_OFF);
	port_write(port, AHCI_PX_FBU, 0);

	port_write(port, AHCI_PX_IS, 0xFFFFFFFFu);
	port_write(port, AHCI_PX_SERR, 0xFFFFFFFFu);
	port_write(port, AHCI_PX_IE, ahci_irq_enabled ? AHCI_PX_IE_MASK : 0);

	uint32_t cmd = port_read(port, AHCI_PX_CMD);
	cmd |= AHCI_PX_CMD_FRE;
	port_write(port, AHCI_PX_CMD, cmd);

	uint32_t deadline = (uint32_t)timer_get_ticks() + AHCI_TIMEOUT_TICKS;
	while (port_read(port, AHCI_PX_TFD) & (AHCI_PX_TFD_BSY | AHCI_PX_TFD_DRQ)) {
		if (ahci_timed_out(deadline)) {
			klog(KLOG_WARN, "ahci: port %u stuck in TFD 0x%x\n", port->port_index, port_read(port, AHCI_PX_TFD));
			ahci_port_stop(port);
			return -1;
		}
	}

	cmd = port_read(port, AHCI_PX_CMD);
	cmd |= AHCI_PX_CMD_ST;
	port_write(port, AHCI_PX_CMD, cmd);

	return 0;
}

static void ahci_port_free(ahci_port_t* port) {
	if (port->port_index < AHCI_MAX_PORTS) {
		ahci_ports[port->port_index] = nullptr;
	}

	if (port->regs) {
		port_write(port, AHCI_PX_IE, 0);
		port_write(port, AHCI_PX_IS, 0xFFFFFFFFu);
	}

	if (port->dma_page) {
		vmalloc_free_pages(port->dma_page, 1);
	}

	if (port->bounce) {
		vmalloc_free_pages(port->bounce, 1);
	}

	kfree(port);
}

static int ahci_rw(ahci_port_t* port, uint64_t lba, void* buf, size_t count, bool write) {
	if (count == 0) {
		return BLOCK_OK;
	}

	if (lba > port->block_count || count > port->block_count - lba) {
		return BLOCK_ERR_INVAL;
	}

	size_t chunk_limit = AHCI_MAX_CHUNK_SECTORS;
	size_t prd_limit = ((size_t)(AHCI_PRDT_MAX - 2) * PAGE_SIZE) / port->sector_size;

	if (prd_limit == 0) {
		prd_limit = 1;
	}

	if (chunk_limit > prd_limit) {
		chunk_limit = prd_limit;
	}

	ahci_port_acquire(port);

	int rc = BLOCK_OK;
	size_t done = 0;

	while (done < count) {
		size_t chunk = count - done;
		if (chunk > chunk_limit) {
			chunk = chunk_limit;
		}

		void* chunk_buf = (uint8_t*)buf + done * port->sector_size;

		if (ahci_xfer_chunk(port, lba + done, chunk_buf, chunk, write) != 0) {
			rc = BLOCK_ERR_IO;
			break;
		}

		done += chunk;
	}

	if (rc == BLOCK_OK && write && port->volatile_write_cache && port->has_flush) {
		if (ahci_flush_cache(port) != 0) {
			rc = BLOCK_ERR_IO;
		}
	}

	ahci_port_release(port);
	return rc;
}

static int ahci_read(void* impl, uint64_t block, void* buf, size_t count) {
	return ahci_rw((ahci_port_t*)impl, block, buf, count, false);
}

static int ahci_write(void* impl, uint64_t block, const void* buf, size_t count) {
	return ahci_rw((ahci_port_t*)impl, block, (void*)buf, count, true);
}

static uint64_t ahci_count(void* impl) {
	return ((ahci_port_t*)impl)->block_count;
}

static const block_ops_t ahci_ops = {
	.read = ahci_read,
	.write = ahci_write,
	.count = ahci_count,
};

static int ahci_atapi_read(void* impl, uint64_t block, void* buf, size_t count) {
	ahci_port_t* port = (ahci_port_t*)impl;

	if (count == 0) {
		return BLOCK_OK;
	}

	if (block > port->block_count || count > port->block_count - block) {
		return BLOCK_ERR_INVAL;
	}

	size_t chunk_limit = ((size_t)(AHCI_PRDT_MAX - 2) * PAGE_SIZE) / port->sector_size;

	if (chunk_limit == 0) {
		chunk_limit = 1;
	}

	if (chunk_limit > ATAPI_MAX_TRANSFER) {
		chunk_limit = ATAPI_MAX_TRANSFER;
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

static bool ahci_port_attach(volatile uint32_t* hba, unsigned index) {
	ahci_port_t* port = kmalloc(sizeof(*port), alignof(ahci_port_t));

	if (!port) {
		klog(KLOG_WARN, "ahci: no memory for port %u state\n", index);
		return false;
	}

	memset(port, 0, sizeof(*port));
	wait_queue_init(&port->lock_waiters);
	wait_queue_init(&port->irq_waiters);
	port->port_index = (uint8_t)index;
	port->regs = (volatile uint32_t*)((uint8_t*)hba + AHCI_PORT_BASE + index * AHCI_PORT_STRIDE);

	uint32_t ssts = port_read(port, AHCI_PX_SSTS);
	if ((ssts & AHCI_SSTS_DET_MASK) != AHCI_SSTS_DET_PRESENT) {
		kfree(port);
		return false;
	}

	uint32_t sig = port_read(port, AHCI_PX_SIG);
	bool atapi = (sig == AHCI_SIG_ATAPI);

	if (!atapi && sig != AHCI_SIG_ATA) {
		klog(KLOG_INFO, "ahci: port %u has signature 0x%08x, skipping\n", index, sig);
		kfree(port);
		return false;
	}

	port->is_atapi = atapi;

	if (index < AHCI_MAX_PORTS) {
		ahci_ports[index] = port;
	}

	port->dma_page = vmalloc_pages(1);
	port->bounce = vmalloc_pages(1);
	if (!port->dma_page || !port->bounce) {
		klog(KLOG_WARN, "ahci: port %u cannot allocate DMA buffers\n", index);
		ahci_port_free(port);
		return false;
	}

	port->dma_page_phys = memman_get_phys((uint32_t)port->dma_page);
	port->bounce_phys = memman_get_phys((uint32_t)port->bounce);
	if (port->dma_page_phys == 0 || port->bounce_phys == 0) {
		klog(KLOG_WARN, "ahci: port %u DMA buffers are not physically mapped\n", index);
		ahci_port_free(port);
		return false;
	}

	if (ahci_port_start(port) != 0) {
		klog(KLOG_WARN, "ahci: port %u failed to start\n", index);
		ahci_port_free(port);
		return false;
	}

	uint8_t identify = atapi ? ATA_CMD_IDENTIFY_PACKET : ATA_CMD_IDENTIFY;

	if (ahci_identify(port, identify) != 0) {
		klog(KLOG_WARN, "ahci: port %u IDENTIFY%s failed\n", index, atapi ? " PACKET" : "");
		ahci_port_stop(port);
		ahci_port_free(port);
		return false;
	}

	if (atapi) {
		if (ahci_atapi_read_capacity(port) != 0 || port->block_count == 0) {
			klog(KLOG_WARN, "ahci: port %u READ CAPACITY failed\n", index);
			ahci_port_stop(port);
			ahci_port_free(port);
			return false;
		}
	} else if (!ahci_apply_identify(port, (const uint16_t*)port->bounce)) {
		klog(KLOG_WARN, "ahci: port %u reports no sectors\n", index);
		ahci_port_stop(port);
		ahci_port_free(port);
		return false;
	}

	char path[32];
	const block_ops_t* ops = &ahci_ops;

	if (atapi) {
		int num = next_cdrom_number++;
		ahci_format(path, sizeof(path), "/dvc/cdrom/%d", num);
		ops = &ahci_atapi_ops;
	} else {
		int num = next_sata_disk++;
		ahci_format(path, sizeof(path), "/dvc/ahci/%d", num);
	}

	block_dev_t* disk = block_register(path, ops, port, port->sector_size, port->block_count);

	if (!disk) {
		klog(KLOG_WARN, "ahci: cannot register %s\n", path);
		ahci_port_stop(port);
		ahci_port_free(port);
		return false;
	}

	if (atapi) {
		klog(
			KLOG_INFO,
			"ahci: port %u: %s (ATAPI), %llu sectors x %u bytes\n",
			index, path, (unsigned long long)port->block_count, port->sector_size
		);
		return true;
	}

	klog(
		KLOG_INFO,
		"ahci: port %u: %s, %llu sectors x %u bytes, flush=%s\n",
		index, path, (unsigned long long)port->block_count, port->sector_size,
		port->has_flush ? "yes" : "no"
	);

	pardet_create_partitions(path);
	return true;
}

void ahci_init(void) {
	volatile uint32_t* hba = nullptr;
	uint8_t irq_line = 0;

	if (ahci_pci_setup(&hba, &irq_line) != 0) {
		return;
	}

	if (ahci_controller_init(hba) != 0) {
		return;
	}

	if (irq_line > 0 && irq_line < 16) {
		ahci_irq_vector = (uint8_t)(32 + irq_line);
		register_handler(ahci_irq_vector, ahci_irq_handler);
		ahci_irq_enabled = true;
	} else {
		klog(KLOG_WARN, "ahci: no usable PCI IRQ (line %u), polling instead\n", irq_line);
	}

	uint32_t pi = hba_read(hba, AHCI_PI);
	klog(KLOG_INFO, "ahci: implemented ports 0x%08x\n", pi);

	for (unsigned n = 0; n < AHCI_MAX_PORTS; n++) {
		if (!(pi & (1u << n))) {
			continue;
		}

		ahci_port_attach(hba, n);
	}

	if (ahci_irq_enabled) {
		uint32_t ghc = hba_read(hba, AHCI_GHC);
		hba_write(hba, AHCI_GHC, ghc | AHCI_GHC_AE | AHCI_GHC_IE);
		klog(KLOG_INFO, "ahci: using IRQ %u (vector %u)\n", irq_line, ahci_irq_vector);
	}
}
