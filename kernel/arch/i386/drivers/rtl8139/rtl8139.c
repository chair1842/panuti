/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "../../io.h"
#include <kernel/klog.h>
#include <kernel/pci.h>
#include <kernel/rtl8139.h>
#include <kernel/timer.h>

#define RTL8139_PCI_REG_COMMAND 0x04
#define RTL8139_PCI_REG_BAR0 0x10

#define RTL8139_PCI_CMD_IO_SPACE 0x0001
#define RTL8139_PCI_CMD_BUS_MASTER 0x0004

#define RTL8139_REG_IDR0 0x00
#define RTL8139_REG_CR 0x37
#define RTL8139_REG_CONFIG1 0x52

#define RTL8139_CR_RST 0x10
#define RTL8139_RESET_TIMEOUT_TICKS 100

#define RTL8139_IO_BAR_MASK 0xFFFCu

typedef struct rtl8139 {
	uint16_t io_base;
	uint8_t mac[6];
	bool present;
} rtl8139_t;

static rtl8139_t rtl8139;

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

bool rtl8139_init(void) {
	pci_device_info_t dev;

	rtl8139.present = false;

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
	rtl8139.present = true;

	klog(
		KLOG_INFO,
		"rtl8139: %02x:%02x.%x, BAR0 0x%04x, command 0x%x -> 0x%x, MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
		dev.bus, dev.device, dev.function, io_base, command,
		pci_cfg_read16(dev.bus, dev.device, dev.function, RTL8139_PCI_REG_COMMAND),
		rtl8139.mac[0], rtl8139.mac[1], rtl8139.mac[2],
		rtl8139.mac[3], rtl8139.mac[4], rtl8139.mac[5]
	);

	return true;
}

bool rtl8139_present(void) {
	return rtl8139.present;
}

const uint8_t* rtl8139_mac(void) {
	return rtl8139.mac;
}

uint16_t rtl8139_io_base(void) {
	return rtl8139.io_base;
}
