/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "control.h"
#include "graph.h"
#include "runners.h"
#include "targetreg.h"
#include <panuti/event.h>
#include <panuti/handle.h>
#include <panuti/registry.h>
#include <panuti/syscall/syscallsf.h>
#include <string.h>
#include "targetl.h"

#define CONTROL_DIR "/svc/pint"
#define CONTROL_START "/svc/pint/start"
#define CONTROL_STOP "/svc/pint/stop"
#define CONTROL_RESTART "/svc/pint/restart"
#define CONTROL_RELOAD "/svc/pint/reload"

static char start_buf[128];
static size_t start_len;
static char stop_buf[128];
static size_t stop_len;
static char restart_buf[128];
static size_t restart_len;
static bool reload_requested;

static void trim_name(char* s) {
	size_t n = strlen(s);
	while (n > 0) {
		char c = s[n - 1];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			s[n - 1] = '\0';
			n--;
			continue;
		}
		
		break;
	}
}

static void handle_start_name(const char* name) {
	if (!name || *name == '\0') {
		return;
	}
	
	if (strcmp(name, "default") == 0) {
		pint_printf("pint: control: refusing to start default\n");
		return;
	}
	
	target_t* t = targetreg_find(name);
	if (!t) {
		pint_printf("pint: control: unknown target '%s'\n", name);
		return;
	}
	
	if (t->state == TARGSTATE_RUNNING || t->state == TARGSTATE_DONE) {
		return;
	}
	
	if (!graph_start_target(name)) {
		pint_printf("pint: control: failed to start '%s'\n", name);
	}
}

static void handle_stop_name(const char* name) {
	if (!name || *name == '\0') {
		return;
	}
	
	if (strcmp(name, "default") == 0) {
		pint_printf("pint: control: refusing to stop default\n");
		return;
	}
	
	target_t* t = targetreg_find(name);
	if (!t) {
		pint_printf("pint: control: unknown target '%s'\n", name);
		return;
	}
	
	if (!graph_stop_target(name)) {
		pint_printf("pint: control: failed to stop '%s'\n", name);
	}
}

static void handle_restart_name(const char* name) {
	if (!name || *name == '\0') {
		return;
	}
	
	if (strcmp(name, "default") == 0) {
		pint_printf("pint: control: refusing to restart default\n");
		return;
	}
	
	target_t* t = targetreg_find(name);
	if (!t) {
		pint_printf("pint: control: unknown target '%s'\n", name);
		return;
	}
	
	if (t->kind != TARGKIND_SERVICE) {
		pint_printf("pint: control: restart is services only (%s)\n", name);
		return;
	}
	
	if (!service_restart(t)) {
		pint_printf("pint: control: failed to restart '%s'\n", name);
	}
}

static void consume_buf(char* buf, size_t* len, void (*handle)(const char*)) {
	char tmp[128];
	size_t n = 0;
	for (size_t i = 0; i < *len; i++) {
		char c = buf[i];
		if (c == '\n' || c == '\0') {
			tmp[n] = '\0';
			trim_name(tmp);
			if (tmp[0] != '\0') {
				handle(tmp);
			}
			
			n = 0;
			continue;
		}
		
		if (n + 1 < sizeof(tmp)) {
			tmp[n++] = c;
		}
	}

	if (n > 0) {
		memmove(buf, tmp, n);
		*len = n;
	} else {
		*len = 0;
	}
}

static void on_start(int fd, void* arg) {
	(void)arg;
	char chunk[64];
	int r = handle_read(fd, chunk, sizeof(chunk));
	if (r <= 0) {
		return;
	}
	
	if (start_len + (size_t)r > sizeof(start_buf)) {
		start_len = 0;
		return;
	}
	
	memcpy(start_buf + start_len, chunk, (size_t)r);
	start_len += (size_t)r;
	consume_buf(start_buf, &start_len, handle_start_name);
}

static void on_stop(int fd, void* arg) {
	(void)arg;
	char chunk[64];
	int r = handle_read(fd, chunk, sizeof(chunk));
	if (r <= 0) {
		return;
	}
	
	if (stop_len + (size_t)r > sizeof(stop_buf)) {
		stop_len = 0;
		return;
	}
	
	memcpy(stop_buf + stop_len, chunk, (size_t)r);
	stop_len += (size_t)r;
	consume_buf(stop_buf, &stop_len, handle_stop_name);
}

static void on_restart(int fd, void* arg) {
	(void)arg;
	char chunk[64];
	int r = handle_read(fd, chunk, sizeof(chunk));
	if (r <= 0) {
		return;
	}
	
	if (restart_len + (size_t)r > sizeof(restart_buf)) {
		restart_len = 0;
		return;
	}
	
	memcpy(restart_buf + restart_len, chunk, (size_t)r);
	restart_len += (size_t)r;
	consume_buf(restart_buf, &restart_len, handle_restart_name);
}

static void on_reload(int fd, void* arg) {
	(void)arg;
	char chunk[32];
	int r = handle_read(fd, chunk, sizeof(chunk));
	if (r <= 0) {
		return;
	}
	
	reload_requested = true;
}

static bool mkpipe_and_watch(const char* path, ev_callback_t cb) {
	(void)panutisysf_mkpipe(path);
	int fd = handle_open(path);
	if (fd < 0) {
		return false;
	}
	
	if (ev_add(fd, cb, NULL) != 0) {
		handle_close(fd);
		return false;
	}
	
	return true;
}

static bool mkpoint_and_watch(const char* path, ev_callback_t cb) {
	(void)panutisysf_mkpoint(path);
	int fd = handle_open(path);
	if (fd < 0) {
		return false;
	}
	
	if (ev_add(fd, cb, NULL) != 0) {
		handle_close(fd);
		return false;
	}
	
	return true;
}

void pint_control_poll(void) {
	if (!reload_requested) {
		return;
	}
	
	reload_requested = false;

	pint_printf("pint: reloading targets\n");
	if (!load_targets()) {
		pint_printf("pint: target reload failed\n");
		return;
	}
	
	if (!graph_reload()) {
		pint_printf("pint: graph reload failed\n");
	}
}

bool pint_control_init(void) {
	mkdir("/svc");
	mkdir(CONTROL_DIR);

	bool ok = true;
	ok = mkpipe_and_watch(CONTROL_START, on_start) && ok;
	ok = mkpipe_and_watch(CONTROL_STOP, on_stop) && ok;
	ok = mkpipe_and_watch(CONTROL_RESTART, on_restart) && ok;
	ok = mkpoint_and_watch(CONTROL_RELOAD, on_reload) && ok;
	return ok;
}
