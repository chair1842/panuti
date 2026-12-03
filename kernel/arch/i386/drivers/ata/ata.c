/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "ide.h"
#include <stdint.h>
#include <stddef.h>
#include "../../io.h"
#include <kernel/ata/ata.h>
#include <kernel/block/block.h>
#include <kernel/memman/slab.h>
#include <kernel/klog.h>
#include <kernel/pardet.h>
#include <string.h>
#include <kernel/sched/sched.h>
#include <kernel/irq.h>

// lba28 tops out here: 28 address bits, 512 byte sectors
#define ATA_MAX_LBA28 0x0FFFFFFFULL

// sectors per command. the taskfile holds a count in 8 bits (0 meaning 256),
// but 128 keeps the chunks a power of two and comfortably under the limit
#define ATA_CHUNK_SECTORS 128

#define ATA_DMA_CHUNK_SECTORS 256

// rep insw/outsw take their counter in cx, so a single rep is capped at 65535
// words. 32768 leaves headroom and lands on a tidy 64 KiB
#define ATA_MAX_TRANSFER_WORDS 32768

// ATA strings in the identify data are byte swapped pairs with the trailing
// space and nul already stripped. the first character of the string sits in
// the *high* byte of each word, so read it back out in that order
static void ata_string(const uint16_t* words, size_t first_word, size_t word_count, char* out, size_t out_size) {
	size_t o = 0;

	for (size_t i = 0; i < word_count && o + 1 < out_size; i++) {
		uint16_t w = words[first_word + i];
		char bytes[3] = { (char)(w >> 8), (char)(w & 0xFF), '\0' };

		for (size_t b = 0; b < 2 && o + 1 < out_size; b++) {
			if (bytes[b] == '\0') {
				bytes[b] = ' ';
			}
			out[o++] = bytes[b];
		}
	}

	out[o] = '\0';

	// trim the trailing padding the spec leaves behind
	while (o > 0 && out[o - 1] == ' ') {
		out[--o] = '\0';
	}
}

// pull the geometry out of an identify payload and stash it on the drive
static void ata_apply_identify(ide_drive_t* drv, const uint16_t* words) {
	// word 49 bit 9: does this drive do 48 bit addressing?
	drv->lba48 = (words[49] & 0x0200) != 0;

	drv->dma_ok = drv->channel->dma_ok && (words[49] & 0x0100) != 0;

	// word 83 bit 10: writes land in a cache the drive may not have flushed
	drv->volatile_write_cache = (words[83] & 0x0400) != 0;
	drv->has_flush = (words[83] & 0x1000) != 0;

	// words 60-61: addressable sectors as the drive sees it under lba28
	uint32_t lo28 = (uint32_t)words[60] | ((uint32_t)words[61] << 16);
	if (lo28 > ATA_MAX_LBA28) {
		lo28 = ATA_MAX_LBA28;
	}

	uint64_t sectors = lo28;

	if (drv->lba48) {
		// words 100-103: the total the drive counts in 48 bit space. prefer it
		// whenever it is believable, *not* only when its top half is nonzero:
		// the upper 16 bits are zero for every disk under 128 PiB, so a naive
		// "is the high word set" test silently caps a 130 GiB drive at 128 GiB.
		//
		// drives that advertise lba48 without implementing the pair leave these
		// words at zero or all ones, and a 48 bit total below the 28 bit one is
		// nonsense, so treat those as unimplemented
		uint64_t total = (uint64_t)words[100] | ((uint64_t)words[101] << 16) |
			((uint64_t)words[102] << 32) | ((uint64_t)words[103] << 48);

		if (total != 0 && total != 0x0000FFFFFFFFFFFFULL && total >= sectors) {
			sectors = total;
		}
	}

	// words 106-107: logical sector size. 4096 byte advanced format drives lie
	// to anyone who assumes 512, so trust the drive
	drv->sector_size = (uint32_t)words[106] | ((uint32_t)words[107] << 16);
	if (drv->sector_size != 512 && drv->sector_size != 1024 &&
	    drv->sector_size != 2048 && drv->sector_size != 4096) {
		drv->sector_size = 512;
	}

	drv->block_count = sectors;
}

static uint8_t ata_head(ide_drive_t* drv) {
	return drv->index ? (ATA_HEAD_SLAVE | ATA_HEAD_LBA) : (ATA_HEAD_MASTER | ATA_HEAD_LBA);
}

static void ata_hob(ide_channel_t* ch, bool enable) {
	if (enable) {
		ide_control_update(ch, ATA_DCR_HOB, 0);
	} else {
		ide_control_update(ch, 0, ATA_DCR_HOB);
	}
}

static bool ata_use_lba48(ide_drive_t* drv, uint64_t lba, size_t sectors) {
	if (!drv->lba48) {
		return false;
	}

	if (lba > ATA_MAX_LBA28) {
		return true;
	}

	if (sectors == 0) {
		return false;
	}

	return lba + sectors - 1 > ATA_MAX_LBA28;
}

// report whatever the drive put in the error register, then swallow it
static void ata_report(ide_drive_t* drv, const char* what) {
	ide_channel_t* ch = drv->channel;
	klog(KLOG_WARN, "ata: %s failed on 0x%x %s: %s\n", what, ch->io_base,
		 drv->index ? "slave" : "master",
		 ide_error_string(ide_read_reg(ch, ATA_REG_ERROR)));
}

static void ata_setup_taskfile(ide_drive_t* drv, uint64_t lba, size_t sectors, bool use_lba48) {
	ide_channel_t* ch = drv->channel;

	if (use_lba48) {
		ata_hob(ch, true);

		ide_write_reg(ch, ATA_REG_FEATURES, 0x00);
		ide_write_reg(ch, ATA_REG_SECCOUNT, (uint8_t)(sectors >> 8));
		ide_write_reg(ch, ATA_REG_LBA_LO, (uint8_t)(lba >> 24));
		ide_write_reg(ch, ATA_REG_LBA_MID, (uint8_t)(lba >> 32));
		ide_write_reg(ch, ATA_REG_LBA_HI, (uint8_t)(lba >> 40));
		ide_write_reg(ch, ATA_REG_DRIVE_HEAD, ata_head(drv) | (uint8_t)((lba >> 48) & 0x0F));

		ata_hob(ch, false);
	}

	ide_write_reg(ch, ATA_REG_FEATURES, 0x00);
	ide_write_reg(ch, ATA_REG_SECCOUNT, (uint8_t)sectors);
	ide_write_reg(ch, ATA_REG_LBA_LO, (uint8_t)lba);
	ide_write_reg(ch, ATA_REG_LBA_MID, (uint8_t)(lba >> 8));
	ide_write_reg(ch, ATA_REG_LBA_HI, (uint8_t)(lba >> 16));
	ide_write_reg(ch, ATA_REG_DRIVE_HEAD, ata_head(drv) | (uint8_t)((lba >> 24) & 0x0F));
}

static void ata_issue(ide_drive_t* drv, uint8_t command) {
	ide_write_reg(drv->channel, ATA_REG_COMMAND, command);
}

// one chunk, one command. read pulls sectors in, write pushes them out
static int ata_xfer_chunk(ide_drive_t* drv, uint64_t lba, void* buf, size_t sectors, bool write) {
	ide_channel_t* ch = drv->channel;
	bool use_lba48 = ata_use_lba48(drv, lba, sectors);
	size_t words = drv->sector_size / 2;

	if (ide_wait_ready(ch, ATA_TIMEOUT_TICKS) < 0) {
		klog(KLOG_WARN, "ata: drive stuck busy on 0x%x %s\n", ch->io_base,
			 drv->index ? "slave" : "master");
		return BLOCK_ERR_IO;
	}

	ata_setup_taskfile(drv, lba, sectors, use_lba48);

	uint8_t command;
	if (write) {
		command = use_lba48 ? ATA_CMD_WRITE_SECTORS_EXT : ATA_CMD_WRITE_SECTORS;
	} else {
		command = use_lba48 ? ATA_CMD_READ_SECTORS_EXT : ATA_CMD_READ_SECTORS;
	}

	ata_issue(drv, command);

	int status = ide_wait_drq(ch, ATA_TIMEOUT_TICKS);
	if (status < 0) {
		klog(KLOG_WARN, "ata: no data phase on 0x%x %s, lba %llu\n", ch->io_base,
			 drv->index ? "slave" : "master", (unsigned long long)lba);
		return BLOCK_ERR_IO;
	}

	if (status & ATA_SR_ERR) {
		ata_report(drv, write ? "WRITE SECTORS" : "READ SECTORS");
		return BLOCK_ERR_IO;
	}

	// the drive streams one sector per data phase and only re-asserts DRQ once
	// the sector we just took is fully consumed, so a multi sector command has
	// to be drained a sector at a time. doing it in one rep string would read
	// past the buffer the drive has queued up for us
	for (size_t i = 0; i < sectors; i++) {
		uint8_t* p = (uint8_t*)buf + (i * drv->sector_size);

		if (i > 0) {
			status = ide_wait_drq(ch, ATA_TIMEOUT_TICKS);
			if (status < 0) {
				klog(KLOG_WARN, "ata: transfer stalled after %zu of %zu sectors on 0x%x %s\n",
						i, sectors, ch->io_base, drv->index ? "slave" : "master");
				return BLOCK_ERR_IO;
			}
			if (status & ATA_SR_ERR) {
				ata_report(drv, write ? "WRITE SECTORS" : "READ SECTORS");
				return BLOCK_ERR_IO;
			}
		}

		if (write) {
			outsw(ch->io_base + ATA_REG_DATA, p, words);
		} else {
			insw(ch->io_base + ATA_REG_DATA, p, words);
		}
	}

	status = ide_wait_ready(ch, ATA_TIMEOUT_TICKS);
	if (status < 0) {
		klog(KLOG_WARN, "ata: transfer never finished on 0x%x %s\n", ch->io_base,
			 drv->index ? "slave" : "master");
		return BLOCK_ERR_IO;
	}

	if (status & ATA_SR_ERR) {
		// a media change mid-transfer (bit 3) means the drive silently
		// dropped sectors and the count we handed it is now a lie
		uint8_t error = ide_read_reg(ch, ATA_REG_ERROR);
		if (error & ATA_ER_MC) {
			klog(KLOG_WARN, "ata: media changed mid-transfer on 0x%x %s, results are garbage\n",
					ch->io_base, drv->index ? "slave" : "master");
		} else {
			ata_report(drv, write ? "WRITE SECTORS" : "READ SECTORS");
		}
		return BLOCK_ERR_IO;
	}

	return BLOCK_OK;
}

static int ata_xfer_chunk_dma(ide_drive_t* drv, uint64_t lba, void* buf, size_t sectors, bool write) {
	ide_channel_t* ch = drv->channel;
	bool use_lba48 = ata_use_lba48(drv, lba, sectors);
	size_t bytes = sectors * drv->sector_size;

	if (ide_wait_ready(ch, ATA_TIMEOUT_TICKS) < 0) {
		klog(KLOG_WARN, "ata: drive stuck busy on 0x%x %s\n", ch->io_base, drv->index ? "slave" : "master");
		return BLOCK_ERR_IO;
	}

	ata_setup_taskfile(drv, lba, sectors, use_lba48);

	uint8_t prev_control = ch->control;

	if (ide_dma_prepare(ch, buf, bytes) != 0) {
		ide_control_write(ch, prev_control);
		klog(
			KLOG_WARN,
			"ata: cannot describe %zu bytes for DMA on 0x%x %s\n",
			bytes,
			ch->io_base,
			drv->index ? "slave" : "master"
		);
		
		return BLOCK_ERR_IO;
	}

	uint8_t command;
	if (write) {
		command = use_lba48 ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_WRITE_DMA;
	} else {
		command = use_lba48 ? ATA_CMD_READ_DMA_EXT : ATA_CMD_READ_DMA;
	}

	uint32_t flags = irq_save_disable();
	ch->dma_done = false;
	ch->dma_status = 0;
	ch->dma_ata_status = 0;
	ch->dma_waiter = sched_current();
	irq_restore(flags);

	ide_control_update(ch, 0, ATA_DCR_NIEN);

	ata_issue(drv, command);
	ide_dma_start(ch, write);

	int wait = ide_dma_wait(ch, ATA_TIMEOUT_TICKS);

	ide_dma_stop(ch);
	ide_control_write(ch, prev_control);

	if (wait < 0) {
		klog(
			KLOG_WARN,
			"ata: DMA %s %s on 0x%x %s, lba %llu\n",
			write ? "write" : "read",
			wait == IDE_DMA_KILLED ? "interrupted" : "stalled",   // adjust to your error names
			ch->io_base,
			drv->index ? "slave" : "master",
			(unsigned long long)lba
		);
		
		return BLOCK_ERR_IO;
	}

	if (ch->dma_status & IDE_BM_STATUS_ERROR) {
		klog(
			KLOG_WARN,
			"ata: bus master DMA error on 0x%x %s, lba %llu\n",
			ch->io_base,
			drv->index ? "slave" : "master",
			(unsigned long long)lba
		);
		
		return BLOCK_ERR_IO;
	}

	int status = ide_wait_ready(ch, ATA_TIMEOUT_TICKS);
	if (status < 0) {
		klog(
			KLOG_WARN,
			"ata: DMA transfer never finished on 0x%x %s\n",
			ch->io_base,
			drv->index ? "slave" : "master"
		);
		
		return BLOCK_ERR_IO;
	}

	if (status & ATA_SR_ERR) {
		uint8_t error = ide_read_reg(ch, ATA_REG_ERROR);
		if (error & ATA_ER_MC) {
			klog(
				KLOG_WARN,
				"ata: media changed mid-transfer on 0x%x %s, results are garbage\n",
				ch->io_base,
				drv->index ? "slave" : "master"
			);
		} else {
			ata_report(drv, write ? "WRITE DMA" : "READ DMA");
		}
		
		return BLOCK_ERR_IO;
	}

	return BLOCK_OK;
}

// tell the drive to push its write cache out to the platters. a drive that
// admits it has a volatile write cache is telling us our data is still in
// ram, so this is not optional after a write
static int ata_flush_cache(ide_drive_t* drv) {
	if (!drv->has_flush) {
		return BLOCK_OK;
	}

	ide_channel_t* ch = drv->channel;
	bool use_lba48 = drv->lba48;

	if (ide_wait_ready(ch, ATA_TIMEOUT_TICKS) < 0) {
		return BLOCK_ERR_IO;
	}

	if (use_lba48) {
		ata_hob(ch, true);

		ide_write_reg(ch, ATA_REG_FEATURES, 0x00);
		ide_write_reg(ch, ATA_REG_SECCOUNT, 0x00);
		ide_write_reg(ch, ATA_REG_LBA_MID, 0x00);
		ide_write_reg(ch, ATA_REG_LBA_HI, 0x00);
		ide_write_reg(ch, ATA_REG_DRIVE_HEAD, ata_head(drv));
		ata_issue(drv, ATA_CMD_FLUSH_CACHE_EXT);

		ata_hob(ch, false);
	} else {
		ide_write_reg(ch, ATA_REG_FEATURES, 0x00);
		ide_write_reg(ch, ATA_REG_COMMAND, ATA_CMD_FLUSH_CACHE);
	}

	// a flush can take a while on a cold platter, and it can be interrupted
	// by any number of writes the drive feels like finishing first
	int status = ide_wait_ready(ch, ATA_TIMEOUT_TICKS);
	if (status < 0) {
		klog(KLOG_WARN, "ata: FLUSH CACHE timed out on 0x%x %s\n", ch->io_base,
			 drv->index ? "slave" : "master");
		return BLOCK_ERR_IO;
	}

	if (status & ATA_SR_ERR) {
		ata_report(drv, "FLUSH CACHE");
		return BLOCK_ERR_IO;
	}

	return BLOCK_OK;
}

static int ata_rw(ide_drive_t* drv, uint64_t lba, void* buf, size_t count, bool write) {
	ide_channel_t* ch = drv->channel;

	if (lba + count > drv->block_count) {
		return BLOCK_ERR_INVAL;
	}

	// early boot reads (the partition scan) happen before the scheduler exists,
	// and the DMA wait path needs a task to block. use PIO until there is one
	bool dma = drv->dma_ok && sched_current() != nullptr;
	bool bounce = false;

	if (dma) {
		bounce = ide_dma_needs_bounce(buf, count * drv->sector_size);

		if (bounce && (!ch->bounce || ch->bounce_size < drv->sector_size)) {
			dma = false;
			bounce = false;
		}
	}

	size_t max_chunk;

	if (dma) {
		max_chunk = ATA_DMA_CHUNK_SECTORS;

		if (bounce) {
			size_t fit = ch->bounce_size / drv->sector_size;
			if (fit < max_chunk) {
				max_chunk = fit;
			}
		}
	} else {
		max_chunk = ((size_t)ATA_MAX_TRANSFER_WORDS * 2) / drv->sector_size;
		if (max_chunk > ATA_CHUNK_SECTORS) {
			max_chunk = ATA_CHUNK_SECTORS;
		}
	}

	if (max_chunk == 0) {
		max_chunk = 1;
	}

	ide_channel_acquire(ch);

	int rc = BLOCK_OK;
	size_t done = 0;

	while (done < count) {
		size_t chunk = count - done;
		if (chunk > max_chunk) {
			chunk = max_chunk;
		}

		void* chunk_buf = (uint8_t*)buf + done * drv->sector_size;
		void* xfer_buf = bounce ? ch->bounce : chunk_buf;

		if (bounce && write) {
			memcpy(xfer_buf, chunk_buf, chunk * drv->sector_size);
		}

		if (dma) {
			rc = ata_xfer_chunk_dma(drv, lba + done, xfer_buf, chunk, write);
		} else {
			rc = ata_xfer_chunk(drv, lba + done, xfer_buf, chunk, write);
		}

		if (rc != BLOCK_OK) {
			ide_dma_stop(ch);
			ide_soft_reset(ch);
			break;
		}

		if (bounce && !write) {
			memcpy(chunk_buf, xfer_buf, chunk * drv->sector_size);
		}

		done += chunk;
	}

	// one flush for the lot rather than per chunk. the block layer has no
	// sync or close hook to batch this on, so correctness wins over speed
	if (rc == BLOCK_OK && write && drv->volatile_write_cache) {
		rc = ata_flush_cache(drv);
	}

	ide_channel_release(ch);
	return rc;
}

static int ata_read(void* impl, uint64_t block, void* buf, size_t count) {
	return ata_rw((ide_drive_t*)impl, block, buf, count, false);
}

static int ata_write(void* impl, uint64_t block, const void* buf, size_t count) {
	// the signature says const, the wire does not care
	return ata_rw((ide_drive_t*)impl, block, (void*)buf, count, true);
}

static uint64_t ata_count(void* impl) {
	return ((ide_drive_t*)impl)->block_count;
}

static const block_ops_t ata_ops = {
	.read = ata_read,
	.write = ata_write,
	.count = ata_count,
};

static int next_disk_number = 0;

static void ata_attach(ide_drive_t* drv) {
	uint16_t words[256];

	if (ide_identify(drv, words) != 0) {
		klog(KLOG_WARN, "ata: IDENTIFY failed, skipping 0x%x %s\n", drv->channel->io_base,
			 drv->index ? "slave" : "master");
		return;
	}

	ata_apply_identify(drv, words);

	if (drv->block_count == 0) {
		klog(KLOG_WARN, "ata: drive reports no sectors, skipping\n");
		return;
	}

	char model[41];
	ata_string(words, 27, 20, model, sizeof(model));

	klog(KLOG_INFO, "ata: %s, %u sectors x %u bytes, lba48=%s flush=%s dma=%s\n",
		 model, (uint32_t)drv->block_count, drv->sector_size,
		 drv->lba48 ? "yes" : "no", drv->has_flush ? "yes" : "no",
		 drv->dma_ok ? "yes" : "no");

	int num = next_disk_number++;
	if (num > 9) {
		klog(KLOG_WARN, "ata: more than ten disks? really?\n");
	}

	char path[16];
	path[0] = '/';
	path[1] = 'd';
	path[2] = 'v';
	path[3] = 'c';
	path[4] = '/';
	path[5] = 'p';
	path[6] = 'a';
	path[7] = 't';
	path[8] = 'a';
	path[9] = '/';
	path[10] = (char)('0' + num);
	path[11] = '\0';

	block_dev_t* disk = block_register(path, &ata_ops, drv, drv->sector_size, drv->block_count);
	if (!disk) {
		klog(KLOG_WARN, "ata: could not register %s\n", path);
		return;
	}

	klog(KLOG_INFO, "ata: %s registered (%llu sectors)\n", path, (unsigned long long)drv->block_count);

	pardet_create_partitions(path);
}

void ata_init(void) {
	for (int bus = 0; bus < IDE_CHANNEL_COUNT; bus++) {
		ide_channel_t* ch = ide_channel_get(bus);
		if (!ch) continue;

		for (int slot = 0; slot < IDE_SLAVES_PER_CHANNEL; slot++) {
			ide_drive_t* drv = &ch->drives[slot];
			if (!drv->present || drv->is_atapi) continue;
			ata_attach(drv);
		}
	}
}
