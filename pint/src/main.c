/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "graph.h"
#include "runners.h"
#include "status.h"
#include "targetreg.h"
#include "targetl.h"
#include <panuti/mount.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/stat.h>
#include <panuti/pwerop.h>
#include <panuti/event.h>
#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>
#include "control.h"

#define DKRPATH "/dkr"
#define TARGETDIRPATH "/dkr/pda/pint/targets"

typedef struct dkr_candidate {
	const char* dev;
	const char* fstype;
} dkr_candidate_t;

static const dkr_candidate_t candidates[] = {
	{"/dvc/ahci/0p1", "ext2"},
	{"/dvc/ahci/0", "ext2"},
	{"/dvc/ide/0p1", "ext2"},
	{"/dvc/ide/0", "ext2"},
	{"/dvc/cdrom/0", "isofs"},
};

static bool shutdown_requested;
static bool restart_requested;
static bool shutdown_watching;
static bool control_watching;

static void shutdown_callback(int fd, void* arg) {
	(void)fd;
	(void)arg;
	shutdown_requested = true;
}

static void restart_callback(int fd, void* arg) {
	(void)fd;
	(void)arg;
	restart_requested = true;
}

static void shutdown_watch_init(void) {
	mkdir("/svc");

	int fd = (int)panutisysf_mkpoint("/svc/shutdown");
	if (fd >= 0 && ev_add(fd, shutdown_callback, NULL) == 0) {
		shutdown_watching = true;
	}

	fd = (int)panutisysf_mkpoint("/svc/restart");
	if (fd >= 0 && ev_add(fd, restart_callback, NULL) == 0) {
		shutdown_watching = true;
	}

	fd = handle_open("/dvc/acpi/powerbtn");
	if (fd >= 0 && ev_add(fd, shutdown_callback, NULL) == 0) {
		shutdown_watching = true;
	}
}

static int dkrmount_run() {
	mkdir(DKRPATH);

	for (int i = 0; i < (int)(sizeof(candidates) / sizeof(*candidates)); i++) {
		const dkr_candidate_t* c = &candidates[i];
		if (mount(DKRPATH, c->fstype, c->dev)) {
			continue;
		}

		dirent_entry_t d;
		if (stat(TARGETDIRPATH, &d) == 0 && d.type == INODE_DIR) {
			return 0;
		}

		unmount(DKRPATH);
	}

	return -1;
}

static void shutdown_warn() {
	pint_printf("in 30 seconds the machine will poweroff\n");
	sleep(3000);
	pwerop_shutdown();
}

int main() {
	bool tty_ok = pint_tty_init();
	pint_step("tty init", tty_ok);
	
	bool ok = targetreg_init();
	pint_step("target reg init", ok);
	if (!ok) {
		shutdown_warn();
		return -1;
	}

	ok = dkrmount_run() == 0;
	pint_step("mount /dkr", ok);
	if (!ok) {
		shutdown_warn();
		return -1;
	}

	ok = load_targets();
	pint_step("loading targets", ok);
	if (!ok) {
		shutdown_warn();
		return -1;
	}

	ok = graph_init();
	pint_step("graph init", ok);
	if (!ok) {
		shutdown_warn();
		return -1;
	}

	pint_banner();

	shutdown_watch_init();
	control_watching = pint_control_init();

	if (!graph_targ_start()) {
		pint_step("graph start", false);
		shutdown_warn();
		return -1;
	}

	pint_clear();

	while (!shutdown_requested && !restart_requested) {
		service_supervise();
		if (shutdown_watching || control_watching) {
			ev_loop(10);
		} else {
			sleep(10);
		}
		pint_control_poll();
	}

	pint_clear();

	if (!graph_targ_shutdown()) {
		pint_shutdown_step("shutdown", false);
	}

	panutisysf_sync(); // TODO: hmm i think i should add a libc wrapper
	unmount(DKRPATH);

	if (restart_requested) {
		pwerop_reboot();
	} else {
		pwerop_shutdown();
	}

	return 0;
}
