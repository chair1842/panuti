/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/handle/registry.h>
#include <kernel/sched/task.h>
#include <kernel/tty.h>
#include <stdio.h>
#include <kernel/sched/sched.h>
#include <kernel/klog.h>
#include <kernel/kmsg.h>
#include <kernel/memman/info.h>
#include <kernel/proc/proc.h>
#include <kernel/boot_mod.h>
#include <kernel/kpanic.h>
#include <kernel/ata/atapi.h>
#include <kernel/ata/ata.h>
#include <kernel/pardet.h>
#include <kernel/cpu.h>
#include "drivers/kdev/kdev.h"
#include "drivers/time/time.h"
#include <kernel/kbd/dvc.h>
#include <kernel/mouse/dvc.h>
#include <kernel/serial/dvc.h>
#include <kernel/pci.h>
#include <kernel/acpi.h>
#include <kernel/fb/fb.h>
#include <kernel/fb/dvc.h>
#include <kernel/fbcon/dvc.h>
#include <kernel/fbcon/fbcon.h>
#include <kernel/ahci/ahci.h>
#include <kernel/rtl8139.h>
#include <kernel/net.h>

static void idle_task_entry(void) {
    while (1) {
        cpu_idle();
    }
}

void kernel_main(void) {
	registry_init();

	if (fb_init_buffer() == 0) {
		fbcon_initialize();
	}
	
	registry_mkdir("/dvc");
	registry_mkdir("/dvc/ide");
	registry_mkdir("/dvc/ahci");
	registry_mkdir("/dvc/cdrom");
	registry_mkdir("/dvc/time");
	
	registry_mkdir("/sys");

	registry_mkdir("/tty");
	tty_init();

	meminfo_init();
	proc_init();
	
	fbcon_dvc_init();
	
	kbd_init();

	mouse_dvc_init();
	
	kdev_null_register();
	kdev_zero_register();
	kdev_random_register();
	kdev_beepr_register();
	
	timedev_init_coord();
	timedev_uptime_register();
	timedev_boot_register();
	timedev_clock_register();

	kmsg_init();
	fb_dvc_init();

	serial_dvc_init();

	pci_init();

	rtl8139_init();

	ahci_init();

	acpi_init();

	pardet_init();
	ide_init();
	atapi_init();
	ata_init();

	const void* elf_data;
	size_t elf_size;
	if (kernel_get_init_module(&elf_data, &elf_size) != 0) {
		kpanic("no init module available, halting init\n");
	}

	task_t* pint_task = task_create_frelf_user(elf_data, elf_size);
	if (!pint_task) {
		kpanic("failed to create pint task from ELF\n");
	} else {
		task_set_name(pint_task, "pint");
		pint_task->killable = false;
		klog(KLOG_INFO, "pint task created, pid=%d\n", pint_task->pid);
	}
	
	task_t* idle_task = task_create(idle_task_entry);
	if (!idle_task) {
		kpanic("failed to create idle task\n");
	}

	task_set_name(idle_task, "idle");

	if (net_init() != 0) {
		klog(KLOG_WARN, "failed to create net task\n");
	}

	sched_init();
}