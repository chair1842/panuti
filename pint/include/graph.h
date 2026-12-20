/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef PINT_GRAPH_H
#define PINT_GRAPH_H

#include "pint.h"

bool graph_init();
bool graph_targ_start();
bool graph_targ_shutdown();
void graph_target_failed(target_t* target);

#endif