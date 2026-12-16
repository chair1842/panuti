/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_INSTDB_H
#define EMBR_INSTDB_H

#include "info.h"
#include "pkg.h"
#include <stdbool.h>

#define EMBR_IPKG_DIR "/dkr/pda/embr/ipkg"

typedef enum {
	EMBR_INSTALL_FRESH,
	EMBR_INSTALL_UPGRADE,
	EMBR_INSTALL_REINSTALL,
	EMBR_INSTALL_DOWNGRADE
} embr_install_kind_t;

bool embr_db_pkginfo_path(const char* name, char* out, size_t outsz);
bool embr_db_pkgscript_path(const char* name, char* out, size_t outsz);
bool embr_db_read_info(const char* name, embr_pkginfo_t* out, bool* found);
bool embr_db_read_script(const char* name, embr_pkg_script_t* out, bool* found);
bool embr_db_check_state(
	const char* pkgname,
	long new_pkgver,
	bool reinstall,
	bool downgrade,
	embr_install_kind_t* kind_out
);

bool embr_db_check_conflicts(const char* pkgname, const embr_pkg_script_t* script);
bool embr_db_check_deps(const char* requires);

#endif
