/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "graph.h"
#include "runners.h"
#include "targetreg.h"
#include "targetl.h"
#include <stdio.h>
#include <panuti/mount.h>
#include <panuti/process.h>
#include <panuti/registry.h>
#include <panuti/stat.h>
#include <panuti/pwerop.h>
#include <panuti/event.h>
#include <panuti/handle.h>
#include <panuti/syscall/syscallsf.h>

#define DKRPATH "/dkr"
#define TARGETDIRPATH "/dkr/pda/pint/targets"

typedef struct dkr_candidate {
	const char* dev;
	const char* fstype;
} dkr_candidate_t;

static const dkr_candidate_t candidates[] = {
	{"/dvc/pata/0p1", "ext2"},
	{"/dvc/pata/0", "ext2"},
	{"/dvc/cdrom/0", "isofs"},
};

static bool shutdown_requested;
static bool restart_requested;
static bool shutdown_watching;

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
	printf("in 30 seconds the machine will poweroff\n");
	sleep(3000);
	pwerop_shutdown();
}

int main() {
	if (!targetreg_init()) {
		printf("pint: preinit failed, target registry init failed\n");
		shutdown_warn();
		return -1;
	}

	if (dkrmount_run() != 0) {
		printf("pint: preinit failed, dkrmount failed\n");
		shutdown_warn();
		return -1;
	}

	if (!load_targets()) {
		printf("pint: preinit failed, could not open %s\n", TARGETDIRPATH);
		shutdown_warn();
		return -1;
	}

	if (!graph_init()) {
		printf("pint: preinit failed, target graph init failed\n");
		shutdown_warn();
		return -1;
	}

	shutdown_watch_init();

	if (!graph_targ_start()) {
		printf("pint: init failed for some reason\n");
		shutdown_warn();
		return -1;
	}

	while (!shutdown_requested && !restart_requested) {
		service_supervise();
		if (shutdown_watching) {
			ev_loop(10);
		} else {
			sleep(10);
		}
	}

	if (!graph_targ_shutdown()) {
		printf("pint: shutdown had errors\n");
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
