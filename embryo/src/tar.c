/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "tar.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	char name[100];
	char mode[8];
	char uid[8];
	char gid[8];
	char size[12];
	char mtime[12];
	char chksum[8];
	char typeflag;
	char linkname[100];
	char magic[6];
	char version[2];
	char uname[32];
	char gname[32];
	char devmajor[8];
	char devminor[8];
	char prefix[155];
	char pad[12];
} tar_header_t;

static bool is_zero_block(const unsigned char* b) {
	for (size_t i = 0; i < 512; i++) {
		if (b[i] != 0) {
			return false;
		}
	}

	return true;
}

static size_t field_len(const char* field, size_t max) {
	size_t n = 0;

	while (n < max && field[n] != '\0') {
		n++;
	}

	return n;
}

static bool parse_octal_ull(const char* field, size_t max, unsigned long long* out, const char* pkgpath, const char* what) {
	size_t i = 0;
	size_t end = max;
	unsigned long long v = 0;
	int saw = 0;

	while (i < end && (field[i] == ' ' || field[i] == '\0')) {
		i++;
	}

	{
		size_t j = i;

		while (j < end && field[j] != '\0' && field[j] != ' ') {
			j++;
		}

		end = j;
	}

	if (i >= end) {
		*out = 0;
		return true;
	}

	for (; i < end; i++) {
		char c = field[i];
		unsigned int d;

		if (c < '0' || c > '7') {
			printf("embr: %s: invalid %s in tar header\n", pkgpath, what);
			return false;
		}

		d = (unsigned int)(c - '0');
		saw = 1;

		if (v > (~0ULL - d) / 8ULL) {
			printf("embr: %s: %s is too large\n", pkgpath, what);
			return false;
		}

		v = v * 8ULL + d;
	}

	if (!saw) {
		printf("embr: %s: invalid %s in tar header\n", pkgpath, what);
		return false;
	}

	*out = v;
	return true;
}

static unsigned long tar_checksum(const tar_header_t* h) {
	const unsigned char* p = (const unsigned char*)h;
	unsigned long sum = 0;

	for (size_t i = 0; i < 512; i++) {
		if (i >= 148 && i < 156) {
			sum += (unsigned long)' ';
		} else {
			sum += (unsigned long)p[i];
		}
	}

	return sum;
}

static bool valid_magic(const tar_header_t* h) {
	if (memcmp(h->magic, "ustar\0", 6) == 0) {
		return true;
	}

	if (memcmp(h->magic, "ustar ", 6) == 0) {
		return true;
	}

	return false;
}

static bool validate_name(const char* pkgpath, const char* name) {
	const char* p = name;
	size_t len = strlen(name);
	if (len == 0) {
		printf("embr: %s: archive entry has an empty name\n", pkgpath);
		return false;
	}

	if (len >= EMBR_PATH_MAX) {
		printf("embr: %s: archive entry name is too long: '%s'\n", pkgpath, name);
		return false;
	}

	if (name[0] == '/') {
		printf("embr: %s: unsafe absolute path in archive: '%s'\n", pkgpath, name);
		return false;
	}

	while (*p) {
		const char* seg = p;
		size_t seglen = 0;

		while (p[seglen] && p[seglen] != '/') {
			if (p[seglen] == '\\') {
				printf("embr: %s: unsafe path in archive: '%s'\n", pkgpath, name);
				return false;
			}

			seglen++;
		}

		if (seglen == 0) {
			if (*p == '/' && *(p + 1) == '\0') {
				break;
			}

			printf("embr: %s: unsafe empty path component in archive: '%s'\n", pkgpath, name);
			return false;
		}

		if (seglen == 2 && seg[0] == '.' && seg[1] == '.') {
			printf("embr: %s: unsafe path component '..' in archive: '%s'\n", pkgpath, name);
			return false;
		}

		p += seglen;
		if (*p == '/') {
			p++;
			if (*p == '\0') {
				break;
			}
		}
	}

	return true;
}

static const char* normalize_name(const char* name) {
	while (name[0] == '.' && name[1] == '/') {
		name += 2;
	}

	return name;
}

static bool build_name(const tar_header_t* h, char out[EMBR_PATH_MAX], const char* pkgpath) {
	size_t name_len = field_len(h->name, sizeof(h->name));
	size_t prefix_len = field_len(h->prefix, sizeof(h->prefix));
	size_t total = 0;

	out[0] = '\0';

	if (prefix_len > 0) {
		if (prefix_len + 1 + name_len >= EMBR_PATH_MAX) {
			printf("embr: %s: archive entry name is too long\n", pkgpath);
			return false;
		}

		memcpy(out, h->prefix, prefix_len);
		total = prefix_len;
		out[total++] = '/';
		memcpy(out + total, h->name, name_len);
		total += name_len;
		out[total] = '\0';
	} else {
		if (name_len >= EMBR_PATH_MAX) {
			printf("embr: %s: archive entry name is too long\n", pkgpath);
			return false;
		}

		memcpy(out, h->name, name_len);
		out[name_len] = '\0';
	}

	return validate_name(pkgpath, out);
}

static bool read_full(FILE* f, void* buf, size_t n, const char* pkgpath, const char* what) {
	size_t r = fread(buf, 1, n, f);
	if (r != n) {
		if (ferror(f)) {
			printf("embr: %s: failed to read %s\n", pkgpath, what);
		} else {
			printf("embr: %s: unexpected end of file while reading %s\n", pkgpath, what);
		}

		return false;
	}

	return true;
}

static bool skip_bytes(FILE* f, unsigned long long n, const char* pkgpath) {
	while (n > 0) {
		unsigned char buf[512];
		size_t chunk = (n > sizeof(buf)) ? sizeof(buf) : (size_t)n;

		if (!read_full(f, buf, chunk, pkgpath, "archive data")) {
			return false;
		}

		n -= chunk;
	}

	return true;
}

bool embr_ustar_info(const char* pkgpath, embr_pkginfo_t* out) {
	FILE* f = fopen(pkgpath, "rb");
	tar_header_t h;
	int saw_zero = 0;
	int found = 0;
	char* info_buf = NULL;
	size_t info_size = 0;

	if (!f) {
		printf("embr: %s: could not open package\n", pkgpath);
		return false;
	}

	embr_pkginfo_init(out);

	while (1) {
		unsigned char block[512];
		unsigned long long size = 0;
		unsigned long long chksum = 0;
		unsigned long actual;
		char name[EMBR_PATH_MAX];
		char typeflag;
		unsigned long long data_blocks;
		unsigned long long skip;

		if (fread(block, 1, sizeof(block), f) != sizeof(block)) {
			if (ferror(f)) {
				printf("embr: %s: failed to read tar header\n", pkgpath);
				fclose(f);
				free(info_buf);
				return false;
			}

			if (saw_zero) {
				break;
			}

			printf("embr: %s: unexpected end of archive\n", pkgpath);
			fclose(f);
			free(info_buf);
			return false;
		}

		if (is_zero_block(block)) {
			if (saw_zero) {
				break;
			}

			saw_zero = 1;
			continue;
		}

		if (saw_zero) {
			printf("embr: %s: malformed archive (unexpected data after zero block)\n", pkgpath);
			fclose(f);
			free(info_buf);
			return false;
		}

		memcpy(&h, block, sizeof(h));

		if (!valid_magic(&h)) {
			printf("embr: %s: not a valid ustar archive\n", pkgpath);
			fclose(f);
			free(info_buf);
			return false;
		}

		if (!parse_octal_ull(h.chksum, sizeof(h.chksum), &chksum, pkgpath, "checksum")) {
			fclose(f);
			free(info_buf);
			return false;
		}

		actual = tar_checksum(&h);
		if ((unsigned long)chksum != actual) {
			printf("embr: %s: invalid tar header checksum\n", pkgpath);
			fclose(f);
			free(info_buf);
			return false;
		}

		if (!build_name(&h, name, pkgpath)) {
			fclose(f);
			free(info_buf);
			return false;
		}

		typeflag = h.typeflag;
		if (typeflag == '\0') {
			typeflag = '0';
		}

		if (!parse_octal_ull(h.size, sizeof(h.size), &size, pkgpath, "size")) {
			fclose(f);
			free(info_buf);
			return false;
		}

		if (
			typeflag == 'L' ||
			typeflag == 'K' ||
			typeflag == 'x' ||
			typeflag == 'g' ||
		    typeflag == '1' ||
			typeflag == '2' ||
			typeflag == '3' ||
			typeflag == '4' ||
		    typeflag == '6' ||
			typeflag == '7'
		) {
			printf("embr: %s: unsupported tar entry type '%c' for '%s'\n", pkgpath, typeflag, name);
			fclose(f);
			free(info_buf);
			return false;
		}

		if (typeflag != '0' && typeflag != '5') {
			printf(
				"embr: %s: unsupported tar entry type '%c' for '%s'\n",
				pkgpath,
				typeflag ? typeflag : '?',
				name
			);
			
			fclose(f);
			free(info_buf);
			return false;
		}

		data_blocks = (size + 511ULL) / 512ULL;
		skip = data_blocks * 512ULL;

		if (strcmp(normalize_name(name), ".embrpkg.info") == 0) {
			if (typeflag != '0') {
				printf("embr: %s: .embrpkg.info must be a regular file\n", pkgpath);
				fclose(f);
				free(info_buf);
				return false;
			}

			if (found) {
				printf("embr: %s: multiple .embrpkg.info entries\n", pkgpath);
				fclose(f);
				free(info_buf);
				return false;
			}

			if (size > EMBR_INFO_MAX) {
				printf("embr: %s: .embrpkg.info is too large\n", pkgpath);
				fclose(f);
				free(info_buf);
				return false;
			}

			info_buf = (char*)malloc((size_t)size + 1);
			if (!info_buf) {
				printf("embr: %s: out of memory reading .embrpkg.info\n", pkgpath);
				fclose(f);
				return false;
			}

			if (size > 0 && !read_full(f, info_buf, (size_t)size, pkgpath, ".embrpkg.info")) {
				free(info_buf);
				fclose(f);
				return false;
			}

			info_buf[size] = '\0';
			info_size = (size_t)size;
			found = 1;

			if (skip > size) {
				if (!skip_bytes(f, skip - size, pkgpath)) {
					free(info_buf);
					fclose(f);
					return false;
				}
			}

			continue;
		}

		if (skip > 0) {
			if (!skip_bytes(f, skip, pkgpath)) {
				fclose(f);
				free(info_buf);
				return false;
			}
		}
	}

	fclose(f);

	if (!found) {
		printf("embr: %s: missing .embrpkg.info\n", pkgpath);
		free(info_buf);
		return false;
	}

	if (!embr_pkginfo_parse(info_buf, info_size, out, pkgpath)) {
		free(info_buf);
		return false;
	}

	free(info_buf);
	return true;
}
