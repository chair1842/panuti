/* SPDX-License-Identifier: BSD-3-Clause */

#ifndef DNSD_DNS_H
#define DNSD_DNS_H

#include <stddef.h>
#include <stdint.h>

#define DNS_PACKET_MAX 512

typedef enum {
	DNS_REPLY_OK,
	DNS_REPLY_IGNORE,
	DNS_REPLY_NXDOMAIN,
	DNS_REPLY_FAIL,
} dns_reply_t;

size_t dns_build_query(uint8_t* out, size_t cap, uint16_t id, const char* name);

dns_reply_t dns_parse_reply(
	const uint8_t* packet,
	size_t len,
	const uint8_t* query,
	size_t query_len,
	uint8_t ip_out[4],
	uint32_t* ttl_out
);

#endif
