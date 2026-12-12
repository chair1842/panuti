/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "../../io.h"
#include <kernel/klog.h>
#include <kernel/pci.h>
#include <kernel/rtl8139.h>
#include <kernel/timer.h>
#include <kernel/memman/layout.h>
#include <kernel/memman/memman.h>
#include <kernel/memman/vmalloc.h>
#include <string.h>
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/wait.h>
#include "../../intpt/handlers/main.h"
#include <kernel/nic.h>

#define RTL8139_PCI_REG_COMMAND 0x04
#define RTL8139_PCI_REG_BAR0 0x10

#define RTL8139_PCI_CMD_IO_SPACE 0x0001
#define RTL8139_PCI_CMD_BUS_MASTER 0x0004

#define RTL8139_REG_IDR0 0x00
#define RTL8139_REG_TSD0 0x10
#define RTL8139_REG_TSAD0 0x20
#define RTL8139_REG_RBSTART 0x30
#define RTL8139_REG_CR 0x37
#define RTL8139_REG_CAPR 0x38
#define RTL8139_REG_IMR 0x3C
#define RTL8139_REG_ISR 0x3E
#define RTL8139_REG_TCR 0x40
#define RTL8139_REG_RCR 0x44
#define RTL8139_REG_RX_MISSED 0x4C
#define RTL8139_REG_CONFIG1 0x52

#define RTL8139_CR_BUFE 0x01
#define RTL8139_CR_TE 0x04
#define RTL8139_CR_RE 0x08
#define RTL8139_CR_RST 0x10

#define RTL8139_TSD_OK 0x8000
#define RTL8139_TSD_HOST_OWNS 0x2000

#define RTL8139_RX_STATUS_OK 0x0001

#define RTL8139_ISR_ROK 0x0001
#define RTL8139_ISR_RER 0x0002
#define RTL8139_ISR_TOK 0x0004
#define RTL8139_ISR_TER 0x0008
#define RTL8139_ISR_ROV 0x0010
#define RTL8139_ISR_FOV 0x0040

#define RTL8139_ISR_RX_MASK (RTL8139_ISR_ROK | RTL8139_ISR_RER | RTL8139_ISR_ROV | RTL8139_ISR_FOV)
#define RTL8139_ISR_TX_MASK (RTL8139_ISR_TOK | RTL8139_ISR_TER)
#define RTL8139_IMR_MASK (RTL8139_ISR_RX_MASK | RTL8139_ISR_TX_MASK)

#define RTL8139_RX_BUF_LEN 8192u
#define RTL8139_RX_BUF_PAD 16u
#define RTL8139_RX_WRAP_PAD 2048u
#define RTL8139_RX_BUF_TOTAL (RTL8139_RX_BUF_LEN + RTL8139_RX_BUF_PAD + RTL8139_RX_WRAP_PAD)
#define RTL8139_RX_PAGES ((RTL8139_RX_BUF_TOTAL + PAGE_SIZE - 1u) / PAGE_SIZE)

#define RTL8139_TX_SLOTS 4u
#define RTL8139_TX_BUF_LEN 2048u
#define RTL8139_TX_PAGES ((RTL8139_TX_SLOTS * RTL8139_TX_BUF_LEN + PAGE_SIZE - 1u) / PAGE_SIZE)
#define RTL8139_MIN_FRAME 60u

#define RTL8139_RCR_CONFIG (0x0000000Eu | (1u << 7) | (7u << 13) | (7u << 8))
#define RTL8139_TCR_CONFIG ((3u << 24) | (6u << 8) | (8u << 4))

#define RTL8139_RESET_TIMEOUT_TICKS 100
#define RTL8139_TX_TIMEOUT_TICKS 100

#define RTL8139_IO_BAR_MASK 0xFFFCu

typedef struct rtl8139 {
	uint16_t io_base;
	uint8_t mac[6];
	bool present;

	uint8_t irq_line;
	uint8_t irq_vector;
	bool irq_enabled;
	wait_queue_t rx_waiters;

	uint8_t* rx_buf;
	uint32_t rx_buf_phys;
	uint32_t rx_offset;

	uint8_t* tx_buf;
	uint32_t tx_buf_phys;
	bool tx_used[RTL8139_TX_SLOTS];
	uint8_t tx_next;
	nic_t nic;
} rtl8139_t;

static rtl8139_t rtl8139;

static void rtl8139_rx_reset(void);
static void rtl8139_irq_handler(registers_t* regs);
static int rtl8139_nic_send(nic_t* nic, const void* frame, size_t length);
static int rtl8139_nic_recv(nic_t* nic, void* frame, size_t capacity);
static int rtl8139_nic_pending(nic_t* nic);

static void rtl8139_read_mac(void) {
	for (unsigned i = 0; i < sizeof(rtl8139.mac); i++) {
		rtl8139.mac[i] = inb(rtl8139.io_base + RTL8139_REG_IDR0 + i);
	}
}

static bool rtl8139_reset(void) {
	outb(rtl8139.io_base + RTL8139_REG_CONFIG1, 0x00);

	outb(rtl8139.io_base + RTL8139_REG_CR, RTL8139_CR_RST);

	uint64_t started = timer_get_ticks();

	while (inb(rtl8139.io_base + RTL8139_REG_CR) & RTL8139_CR_RST) {
		if (timer_get_ticks() - started > RTL8139_RESET_TIMEOUT_TICKS) {
			return false;
		}

		iowait();
	}

	return true;
}

static bool rtl8139_alloc_dma(uint32_t npages, uint8_t** virt_out, uint32_t* phys_out) {
	uint8_t* virt = vmalloc_pages(npages);

	if (!virt) {
		return false;
	}

	uint32_t first = memman_get_phys((uint32_t)virt);
	bool contiguous = first != 0;

	for (uint32_t i = 1; i < npages && contiguous; i++) {
		if (memman_get_phys((uint32_t)virt + i * PAGE_SIZE) != first + i * PAGE_SIZE) {
			contiguous = false;
		}
	}

	if (contiguous) {
		*virt_out = virt;
		*phys_out = first;
		return true;
	}

	vmalloc_free_pages(virt, npages);

	enum {
		SCAN_MAX = 64
	};
	
	uint32_t frames[SCAN_MAX];
	uint32_t nframes = 0;
	uint32_t run_start = 0;
	uint32_t run_len = 0;
	uint32_t run_index = 0;
	bool found = false;

	uint32_t scan = npages + 32;
	if (scan > SCAN_MAX) {
		scan = SCAN_MAX;
	}

	for (uint32_t i = 0; i < scan; i++) {
		uint32_t phys = memman_alloc_frame();

		if (phys == 0) {
			break;
		}

		frames[nframes] = phys;

		if (run_len > 0 && phys == run_start + run_len * PAGE_SIZE) {
			run_len++;
		} else {
			run_start = phys;
			run_len = 1;
			run_index = nframes;
		}

		nframes++;

		if (run_len == npages) {
			found = true;
			break;
		}
	}

	if (!found) {
		for (uint32_t i = 0; i < nframes; i++) {
			memman_free_frame(frames[i]);
		}

		return false;
	}

	for (uint32_t i = 0; i < nframes; i++) {
		if (i < run_index || i >= run_index + npages) {
			memman_free_frame(frames[i]);
		}
	}

	virt = vmalloc_pages(npages);

	if (!virt) {
		for (uint32_t i = 0; i < npages; i++) {
			memman_free_frame(frames[run_index + i]);
		}

		return false;
	}

	for (uint32_t i = 0; i < npages; i++) {
		uint32_t old = memman_get_phys((uint32_t)virt + i * PAGE_SIZE);

		memman_unmap((uint32_t)virt + i * PAGE_SIZE);

		if (old != 0) {
			memman_free_frame(old);
		}

		if (memman_map((uint32_t)virt + i * PAGE_SIZE, frames[run_index + i], MEMMAN_PRESENT | MEMMAN_RW) != 0) {
			for (uint32_t j = 0; j < i; j++) {
				memman_unmap((uint32_t)virt + j * PAGE_SIZE);
				memman_free_frame(frames[run_index + j]);
			}

			for (uint32_t j = i; j < npages; j++) {
				memman_free_frame(frames[run_index + j]);
			}

			return false;
		}
	}

	*virt_out = virt;
	*phys_out = frames[run_index];

	return true;
}

static bool rtl8139_alloc_buffers(void) {
	if (!rtl8139_alloc_dma(RTL8139_RX_PAGES, &rtl8139.rx_buf, &rtl8139.rx_buf_phys)) {
		klog(KLOG_WARN, "rtl8139: failed to allocate receive buffer\n");
		return false;
	}

	if (!rtl8139_alloc_dma(RTL8139_TX_PAGES, &rtl8139.tx_buf, &rtl8139.tx_buf_phys)) {
		klog(KLOG_WARN, "rtl8139: failed to allocate transmit buffers\n");
		vmalloc_free_pages(rtl8139.rx_buf, RTL8139_RX_PAGES);
		rtl8139.rx_buf = nullptr;
		return false;
	}

	memset(rtl8139.rx_buf, 0, RTL8139_RX_PAGES * PAGE_SIZE);
	memset(rtl8139.tx_buf, 0, RTL8139_TX_PAGES * PAGE_SIZE);

	return true;
}

static void rtl8139_hw_start(void) {
	outl(rtl8139.io_base + RTL8139_REG_RBSTART, rtl8139.rx_buf_phys);

	outb(rtl8139.io_base + RTL8139_REG_CR, RTL8139_CR_RE | RTL8139_CR_TE);

	outl(rtl8139.io_base + RTL8139_REG_RCR, RTL8139_RCR_CONFIG);
	outl(rtl8139.io_base + RTL8139_REG_TCR, RTL8139_TCR_CONFIG);

	for (uint32_t i = 0; i < RTL8139_TX_SLOTS; i++) {
		outl(rtl8139.io_base + RTL8139_REG_TSAD0 + i * 4, rtl8139.tx_buf_phys + i * RTL8139_TX_BUF_LEN);
		rtl8139.tx_used[i] = false;
	}

	rtl8139.tx_next = 0;
	rtl8139.rx_offset = 0;

	outl(rtl8139.io_base + RTL8139_REG_RX_MISSED, 0);

	outw(rtl8139.io_base + RTL8139_REG_ISR, 0xFFFF);
	outw(rtl8139.io_base + RTL8139_REG_IMR, 0);

	outw(rtl8139.io_base + RTL8139_REG_CAPR, 0xFFF0);

	outb(rtl8139.io_base + RTL8139_REG_CR, RTL8139_CR_RE | RTL8139_CR_TE);

	outw(rtl8139.io_base + RTL8139_REG_IMR, rtl8139.irq_enabled ? RTL8139_IMR_MASK : 0);
}

bool rtl8139_init(void) {
	pci_device_info_t dev;

	rtl8139.present = false;
	rtl8139.rx_buf = nullptr;
	rtl8139.tx_buf = nullptr;
	rtl8139.irq_line = 0;
	rtl8139.irq_vector = 0;
	rtl8139.irq_enabled = false;
	wait_queue_init(&rtl8139.rx_waiters);

	if (!pci_find_device(RTL8139_VENDOR_ID, RTL8139_DEVICE_ID, &dev)) {
		klog(KLOG_WARN, "rtl8139: no RTL8139 found\n");
		return false;
	}

	uint32_t bar0 = pci_cfg_read32(dev.bus, dev.device, dev.function, RTL8139_PCI_REG_BAR0);

	if (!(bar0 & 1u)) {
		klog(KLOG_WARN, "rtl8139: BAR0 0x%08x is not an I/O BAR\n", bar0);
		return false;
	}

	uint16_t io_base = (uint16_t)(bar0 & RTL8139_IO_BAR_MASK);

	if (io_base == 0) {
		klog(KLOG_WARN, "rtl8139: BAR0 0x%08x is not assigned\n", bar0);
		return false;
	}

	uint16_t command = pci_cfg_read16(dev.bus, dev.device, dev.function, RTL8139_PCI_REG_COMMAND);
	uint16_t enabled = command | RTL8139_PCI_CMD_IO_SPACE | RTL8139_PCI_CMD_BUS_MASTER;

	if (enabled != command) {
		pci_cfg_write16(dev.bus, dev.device, dev.function, RTL8139_PCI_REG_COMMAND, enabled);
	}

	rtl8139.io_base = io_base;

	if (!rtl8139_reset()) {
		klog(KLOG_WARN, "rtl8139: reset timed out\n");
		return false;
	}

	rtl8139_read_mac();

	if (!rtl8139_alloc_buffers()) {
		return false;
	}

	rtl8139.irq_line = dev.irq_line;

	if (rtl8139.irq_line > 0 && rtl8139.irq_line < 16) {
		rtl8139.irq_vector = (uint8_t)(32 + rtl8139.irq_line);
		register_handler(rtl8139.irq_vector, rtl8139_irq_handler);
		rtl8139.irq_enabled = true;
	}

	rtl8139_hw_start();
	rtl8139.present = true;

	klog(
		KLOG_INFO,
		"rtl8139: %02x:%02x.%x, BAR0 0x%04x, command 0x%x -> 0x%x, MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
		dev.bus, dev.device, dev.function, io_base, command,
		pci_cfg_read16(dev.bus, dev.device, dev.function, RTL8139_PCI_REG_COMMAND),
		rtl8139.mac[0], rtl8139.mac[1], rtl8139.mac[2],
		rtl8139.mac[3], rtl8139.mac[4], rtl8139.mac[5]
	);

	if (rtl8139.irq_enabled) {
		klog(KLOG_INFO, "rtl8139: using IRQ %u (vector %u)\n", rtl8139.irq_line, rtl8139.irq_vector);
	} else {
		klog(KLOG_WARN, "rtl8139: no usable PCI IRQ (line %u), polling only\n", rtl8139.irq_line);
	}

	memcpy(rtl8139.nic.mac, rtl8139.mac, sizeof(rtl8139.mac));
	rtl8139.nic.priv = &rtl8139;
	rtl8139.nic.rx_waitq = &rtl8139.rx_waiters;
	rtl8139.nic.send = rtl8139_nic_send;
	rtl8139.nic.recv = rtl8139_nic_recv;
	rtl8139.nic.pending = rtl8139_nic_pending;

	if (nic_register(&rtl8139.nic) != 0) {
		klog(KLOG_WARN, "rtl8139: failed to register NIC\n");
		return false;
	}

	return true;
}

static bool rtl8139_tx_wait(uint32_t slot) {
	uint64_t started = timer_get_ticks();

	for (;;) {
		uint32_t status = inl(rtl8139.io_base + RTL8139_REG_TSD0 + slot * 4);
		if (status & RTL8139_TSD_HOST_OWNS) {
			if (!(status & RTL8139_TSD_OK)) {
				klog(KLOG_WARN, "rtl8139: transmit slot %u finished with status 0x%08x\n", slot, status);
			}

			return true;
		}

		if (timer_get_ticks() - started > RTL8139_TX_TIMEOUT_TICKS) {
			klog(KLOG_WARN, "rtl8139: transmit slot %u timed out (status 0x%08x)\n", slot, status);
			return false;
		}

		iowait();
	}
}

static bool rtl8139_transmit(const void* frame, uint16_t length) {
	if (!rtl8139.present || !frame || length == 0 || length > RTL8139_TX_BUF_LEN) {
		return false;
	}

	uint16_t tx_length = length < RTL8139_MIN_FRAME ? RTL8139_MIN_FRAME : length;
	uint32_t slot = rtl8139.tx_next;

	if (rtl8139.tx_used[slot] && !rtl8139_tx_wait(slot)) {
		return false;
	}

	uint8_t* buffer = rtl8139.tx_buf + slot * RTL8139_TX_BUF_LEN;

	memcpy(buffer, frame, length);

	if (tx_length > length) {
		memset(buffer + length, 0, tx_length - length);
	}

	outl(rtl8139.io_base + RTL8139_REG_TSAD0 + slot * 4, rtl8139.tx_buf_phys + slot * RTL8139_TX_BUF_LEN);
	outl(rtl8139.io_base + RTL8139_REG_TSD0 + slot * 4, tx_length);

	rtl8139.tx_used[slot] = true;
	rtl8139.tx_next = (slot + 1) % RTL8139_TX_SLOTS;

	return true;
}

static void rtl8139_rx_reset(void) {
	uint8_t cr = inb(rtl8139.io_base + RTL8139_REG_CR);

	outb(rtl8139.io_base + RTL8139_REG_CR, cr & ~RTL8139_CR_RE);
	outl(rtl8139.io_base + RTL8139_REG_RCR, RTL8139_RCR_CONFIG);

	rtl8139.rx_offset = 0;

	outw(rtl8139.io_base + RTL8139_REG_CAPR, 0xFFF0);
	outw(rtl8139.io_base + RTL8139_REG_ISR, 0xFFFF);

	outb(rtl8139.io_base + RTL8139_REG_CR, (cr & ~RTL8139_CR_RE) | RTL8139_CR_RE | RTL8139_CR_TE);
}

static void rtl8139_irq_handler(registers_t* regs) {
	(void)regs;

	uint16_t status = inw(rtl8139.io_base + RTL8139_REG_ISR);

	if (status == 0) {
		return;
	}

	outw(rtl8139.io_base + RTL8139_REG_ISR, status);

	if (status & (RTL8139_ISR_RER | RTL8139_ISR_ROV | RTL8139_ISR_FOV)) {
		klog(KLOG_WARN, "rtl8139: receive error (ISR 0x%04x), resetting receiver\n", status);
		rtl8139_rx_reset();
	}

	if (status & RTL8139_ISR_TER) {
		klog(KLOG_WARN, "rtl8139: transmit error (ISR 0x%04x)\n", status);
	}

	if (status & RTL8139_ISR_RX_MASK) {
		if (rtl8139.rx_waiters.head) {
			wait_queue_wake_all(&rtl8139.rx_waiters);
			sched_schedule();
		}
	}
}

static int rtl8139_receive(void* frame, uint16_t capacity) {
	if (!rtl8139.present) {
		return -1;
	}

	if (inb(rtl8139.io_base + RTL8139_REG_CR) & RTL8139_CR_BUFE) {
		return 0;
	}

	uint32_t ring_offset = rtl8139.rx_offset % RTL8139_RX_BUF_LEN;
	uint32_t header;

	memcpy(&header, rtl8139.rx_buf + ring_offset, sizeof(header));

	uint16_t status = (uint16_t)(header & 0xFFFF);
	uint16_t length = (uint16_t)(header >> 16);

	if (
		!(status & RTL8139_RX_STATUS_OK) ||
		length < 8 ||
		length > RTL8139_MAX_FRAME + 4 ||
		ring_offset + 4u + length > RTL8139_RX_BUF_TOTAL
	) {
		klog(
			KLOG_WARN,
			"rtl8139: bad receive header at %u (status 0x%04x, length %u), resetting receiver\n",
			ring_offset, status, length
		);
		
		rtl8139_rx_reset();
		return -1;
	}

	uint16_t frame_length = (uint16_t)(length - 4);

	if (frame && frame_length <= capacity) {
		memcpy(frame, rtl8139.rx_buf + ring_offset + 4, frame_length);
	}

	rtl8139.rx_offset = (rtl8139.rx_offset + 4u + length + 3u) & ~3u;

	outw(rtl8139.io_base + RTL8139_REG_CAPR, (uint16_t)(rtl8139.rx_offset - 16));

	if (!frame || frame_length > capacity) {
		return -1;
	}

	return frame_length;
}

static int rtl8139_nic_send(nic_t* nic, const void* frame, size_t length) {
	(void)nic;

	if (length > RTL8139_TX_BUF_LEN) {
		return -1;
	}

	return rtl8139_transmit(frame, (uint16_t)length) ? 0 : -1;
}

static int rtl8139_nic_recv(nic_t* nic, void* frame, size_t capacity) {
	(void)nic;

	if (capacity > UINT16_MAX) {
		capacity = UINT16_MAX;
	}

	uint32_t flags = irq_save_disable();
	int length = rtl8139_receive(frame, (uint16_t)capacity);
	irq_restore(flags);

	return length;
}

static int rtl8139_nic_pending(nic_t* nic) {
	(void)nic;
	return !(inb(rtl8139.io_base + RTL8139_REG_CR) & RTL8139_CR_BUFE);
}
