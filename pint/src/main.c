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

	if (!graph_targ_start()) {
		printf("pint: init failed for some reason\n");
		shutdown_warn();
		return -1;
	}

	while (true) {
		service_supervise();
		sleep(10);
	}

	return -1;
}
