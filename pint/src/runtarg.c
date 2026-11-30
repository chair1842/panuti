/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "pint.h"
#include "runners.h"

bool runtarg_auto(target_t* target) {
	switch (target->kind) {
		default:
			return runtarg_temp(target);
	}
}