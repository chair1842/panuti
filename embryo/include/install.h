/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef EMBR_INSTALL_H
#define EMBR_INSTALL_H

#define EMBR_DEFAULT_ROOT "/dkr"

bool embr_cmd_install(const char* pkgpath, const char* root, bool reinstall, bool downgrade);

#endif
