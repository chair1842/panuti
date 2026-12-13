/* SPDX-License-Identifier: BSD-3-Clause */

#include "dns.h"

#include <string.h>

#define DNS_HEADER 12
#define DNS_TYPE_A 1
#define DNS_CLASS_IN 1
#define DNS_LABEL_MAX 63

#define DNS_RCODE_OK 0
#define DNS_RCODE_NXDOMAIN 3

static uint16_t get16(const uint8_t* p) {
	return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get32(const uint8_t* p) {
	return ((uint32_t)get16(p) << 16) | get16(p + 2);
}

static void put16(uint8_t* p, uint16_t v) {
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

size_t dns_build_query(uint8_t* out, size_t cap, uint16_t id, const char* name) {
	size_t name_len = strlen(name);

	if (name_len && name[name_len - 1] == '.') {
		name_len--;
	}

	if (name_len == 0 || name_len > 253 || DNS_HEADER + name_len + 6 > cap) {
		return 0;
	}

	memset(out, 0, DNS_HEADER);
	put16(out, id);
	put16(out + 2, 0x0100);
	put16(out + 4, 1);

	size_t pos = DNS_HEADER;
	size_t start = 0;

	for (size_t i = 0; i <= name_len; i++) {
		if (i < name_len && name[i] != '.') {
			continue;
		}

		size_t label = i - start;
		if (label == 0 || label > DNS_LABEL_MAX) {
			return 0;
		}

		out[pos++] = (uint8_t)label;
		memcpy(out + pos, name + start, label);
		pos += label;
		start = i + 1;
	}

	out[pos++] = 0;
	put16(out + pos, DNS_TYPE_A);
	put16(out + pos + 2, DNS_CLASS_IN);

	return pos + 4;
}

static bool skip_name(const uint8_t* packet, size_t len, size_t* pos) {
	while (*pos < len) {
		uint8_t n = packet[*pos];

		if (n == 0) {
			*pos += 1;
			return true;
		}

		if ((n & 0xC0) == 0xC0) {
			*pos += 2;
			return *pos <= len;
		}

		if (n & 0xC0) {
			return false;
		}

		*pos += 1u + n;
	}

	return false;
}

static uint8_t lower(uint8_t c) {
	return (c >= 'A' && c <= 'Z') ? (uint8_t)(c - 'A' + 'a') : c;
}

dns_reply_t dns_parse_reply(
	const uint8_t* packet,
	size_t len,
	const uint8_t* query,
	size_t query_len,
	uint8_t ip_out[4],
	uint32_t* ttl_out
) {
	if (len < query_len || get16(packet) != get16(query)) {
		return DNS_REPLY_IGNORE;
	}

	uint16_t flags = get16(packet + 2);
	if (!(flags & 0x8000) || get16(packet + 4) != 1) {
		return DNS_REPLY_IGNORE;
	}

	for (size_t i = DNS_HEADER; i < query_len; i++) {
		if (lower(packet[i]) != lower(query[i])) {
			return DNS_REPLY_IGNORE;
		}
	}

	uint16_t rcode = flags & 0x000F;
	if (rcode == DNS_RCODE_NXDOMAIN) {
		return DNS_REPLY_NXDOMAIN;
	}

	if (rcode != DNS_RCODE_OK) {
		return DNS_REPLY_FAIL;
	}

	uint16_t answers = get16(packet + 6);
	size_t pos = query_len;

	for (uint16_t i = 0; i < answers; i++) {
		if (!skip_name(packet, len, &pos) || pos + 10 > len) {
			break;
		}

		uint16_t type = get16(packet + pos);
		uint16_t class = get16(packet + pos + 2);
		uint32_t ttl = get32(packet + pos + 4);
		uint16_t data_len = get16(packet + pos + 8);
		pos += 10;

		if (pos + data_len > len) {
			break;
		}

		if (type == DNS_TYPE_A && class == DNS_CLASS_IN && data_len == 4) {
			memcpy(ip_out, packet + pos, 4);
			*ttl_out = ttl;
			return DNS_REPLY_OK;
		}

		pos += data_len;
	}

	return DNS_REPLY_NXDOMAIN;
}
