/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINTCTL_H
#define PINTCTL_H

#define PINTCTL_SVCDIR "/svc/pint"
#define PINTCTL_START_PATH PINTCTL_SVCDIR "/start"
#define PINTCTL_STOP_PATH PINTCTL_SVCDIR "/stop"
#define PINTCTL_RESTART_PATH PINTCTL_SVCDIR "/restart"
#define PINTCTL_RELOAD_PATH PINTCTL_SVCDIR "/reload"

#define PINTCTL_NAME_MAX 128

int pintctl_start(const char* name);
int pintctl_stop(const char* name);
int pintctl_restart(const char* name);
int pintctl_reload(void);

#endif
