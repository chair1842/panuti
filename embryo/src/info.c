/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "info.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

void embr_pkginfo_init(embr_pkginfo_t* info) {
	memset(info, 0, sizeof(*info));
	info->pkgver = -1;
	info->pkgver_set = 0;
}

static bool is_blank(const char* s) {
	while (*s) {
		if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
			return false;
		}

		s++;
	}

	return true;
}

static void rstrip(char* s) {
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
		s[n - 1] = '\0';
		n--;
	}
}

static char* lskip(char* s) {
	while (*s == ' ' || *s == '\t') {
		s++;
	}

	return s;
}

static bool set_field(const char* pkgpath, const char* key, char* dst, size_t dstsz, const char* value, int* seen) {
	if (*seen) {
		printf("embr: %s: duplicate key '%s'\n", pkgpath, key);
		return false;
	}

	if (strlen(value) >= dstsz) {
		printf("embr: %s: value for '%s' is too long\n", pkgpath, key);
		return false;
	}

	strcpy(dst, value);
	*seen = 1;
	return true;
}

static bool valid_pkg_name(const char* s) {
	if (!s || s[0] == '\0') {
		return false;
	}

	for (const char* p = s; *p; p++) {
		if (
			(*p >= 'a' && *p <= 'z') ||
			(*p >= 'A' && *p <= 'Z') ||
		    (*p >= '0' && *p <= '9') ||
			*p == '-' || *p == '_' ||
		    *p == '.' || *p == '+'
		) {
			continue;
		}

		return false;
	}

	if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) {
		return false;
	}

	return true;
}

static bool parse_pkgver(const char* pkgpath, const char* value, embr_pkginfo_t* out) {
	long v = 0;

	if (out->pkgver_set) {
		printf("embr: %s: duplicate key 'pkgver'\n", pkgpath);
		return false;
	}

	if (value[0] == '\0') {
		printf("embr: %s: pkgver is missing a value\n", pkgpath);
		return false;
	}

	for (const char* p = value; *p; p++) {
		if (*p < '0' || *p > '9') {
			printf("embr: %s: pkgver must be an integer\n", pkgpath);
			return false;
		}

		if (v > (2147483647L - (*p - '0')) / 10L) {
			printf("embr: %s: pkgver is out of range\n", pkgpath);
			return false;
		}

		v = v * 10L + (*p - '0');
	}

	if (strlen(value) >= sizeof(out->pkgver_str)) {
		printf("embr: %s: pkgver is too long\n", pkgpath);
		return false;
	}

	strcpy(out->pkgver_str, value);
	out->pkgver = v;
	out->pkgver_set = 1;
	return true;
}

bool embr_pkginfo_validate(const embr_pkginfo_t* info, const char* pkgpath) {
	(void)info;
	(void)pkgpath;
	return true;
}

bool embr_pkginfo_parse(const char* data, size_t len, embr_pkginfo_t* out, const char* pkgpath) {
	size_t i = 0;
	unsigned long line_no = 0;
	int seen_name = 0;
	int seen_version = 0;
	int seen_description = 0;
	int seen_author = 0;
	int seen_license = 0;
	int seen_homepage = 0;
	int seen_requires = 0;

	embr_pkginfo_init(out);

	while (i < len) {
		size_t start = i;
		size_t end = i;
		char line[EMBR_FIELD_MAX * 2];
		char* eq;
		char* key;
		char* value;
		size_t n;

		while (end < len && data[end] != '\n') {
			end++;
		}

		n = end - start;
		line_no++;

		if (n > 0 && data[start + n - 1] == '\r') {
			n--;
		}

		if (n >= sizeof(line)) {
			printf("embr: %s: .embrpkg.info line %lu is too long\n", pkgpath, line_no);
			return false;
		}

		memcpy(line, data + start, n);
		line[n] = '\0';

		i = (end < len) ? end + 1 : end;

		key = lskip(line);
		if (*key == '\0' || is_blank(key)) {
			continue;
		}

		if (*key == '#') {
			continue;
		}

		eq = strchr(key, '=');
		if (!eq) {
			printf("embr: %s: .embrpkg.info line %lu is malformed (expected key=value)\n", pkgpath, line_no);
			return false;
		}

		*eq = '\0';
		value = eq + 1;
		rstrip(key);
		rstrip(value);

		if (key[0] == '\0') {
			printf("embr: %s: .embrpkg.info line %lu has an empty key\n", pkgpath, line_no);
			return false;
		}

		if (strcmp(key, "name") == 0) {
			if (!set_field(pkgpath, "name", out->name, sizeof(out->name), value, &seen_name)) {
				return false;
			}
		} else if (strcmp(key, "version") == 0) {
			if (!set_field(pkgpath, "version", out->version, sizeof(out->version), value, &seen_version)) {
				return false;
			}
		} else if (strcmp(key, "pkgver") == 0) {
			if (!parse_pkgver(pkgpath, value, out)) {
				return false;
			}
		} else if (strcmp(key, "description") == 0) {
			if (!set_field(pkgpath, "description", out->description, sizeof(out->description), value, &seen_description)) {
				return false;
			}
		} else if (strcmp(key, "author") == 0) {
			if (!set_field(pkgpath, "author", out->author, sizeof(out->author), value, &seen_author)) {
				return false;
			}
		} else if (strcmp(key, "license") == 0) {
			if (!set_field(pkgpath, "license", out->license, sizeof(out->license), value, &seen_license)) {
				return false;
			}
		} else if (strcmp(key, "homepage") == 0) {
			if (!set_field(pkgpath, "homepage", out->homepage, sizeof(out->homepage), value, &seen_homepage)) {
				return false;
			}
		} else if (strcmp(key, "requires") == 0) {
			if (!set_field(pkgpath, "requires", out->requires, sizeof(out->requires), value, &seen_requires)) {
				return false;
			}
		}

		// okay
	}

	if (!seen_name) {
		printf("embr: %s: missing required key 'name'\n", pkgpath);
		return false;
	}

	if (!valid_pkg_name(out->name)) {
		printf("embr: %s: invalid package name '%s'\n", pkgpath, out->name);
		return false;
	}

	if (!seen_version) {
		printf("embr: %s: missing required key 'version'\n", pkgpath);
		return false;
	}

	if (!out->pkgver_set) {
		printf("embr: %s: missing required key 'pkgver'\n", pkgpath);
		return false;
	}

	if (!seen_description) {
		printf("embr: %s: missing required key 'description'\n", pkgpath);
		return false;
	}

	if (!seen_author) {
		printf("embr: %s: missing required key 'author'\n", pkgpath);
		return false;
	}

	if (!seen_license) {
		printf("embr: %s: missing required key 'license'\n", pkgpath);
		return false;
	}

	if (!seen_homepage) {
		printf("embr: %s: missing required key 'homepage'\n", pkgpath);
		return false;
	}

	if (!seen_requires) {
		printf("embr: %s: missing required key 'requires'\n", pkgpath);
		return false;
	}

	return true;
}
