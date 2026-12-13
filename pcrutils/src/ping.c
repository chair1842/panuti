/* SPDX-License-Identifier: BSD-3-Clause */

#include <dnsd/dnsd.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <panuti/net.h>
#include <panuti/process.h>
#include <pcrutils/pcrutils.h>

#define PING_DEFAULT_COUNT 4
#define PING_DEFAULT_INTERVAL 100
#define PING_DEFAULT_SIZE 56
#define PING_MAX_COUNT 1000000
#define PING_MAX_INTERVAL 86400
#define PING_MAX_SIZE 1472
#define PING_PACKET_MAX (8 + PING_MAX_SIZE)
#define PING_ID 0x5041u

#define PING_ICMP_ECHO 8
#define PING_ICMP_ECHO_REPLY 0

static const char HELP[] =
	"ping - a pcrutils utility\n\n"
	"ping sends ICMP echo requests to an IPv4 host and reports the replies\n"
	"waiting for a reply blocks; there is no timeout\n\n"
	"usage:\n"
	"  ping [-c count] [-i interval] [-s size] host\n\n"
	"args:\n"
	"  -c count - stop after count echoes, 4 by default, 0 pings forever\n"
	"  -i interval - wait this many seconds between echoes, 1 by default\n"
	"  -s size - payload size in bytes, 56 by default, at most 1472\n"
	"  -h - prints this help message\n\n"
	"examples:\n"
	"  ping 10.0.2.2\n"
	"  ping -c 10 10.0.2.2\n";

typedef struct ping_args {
	const char* host;
	long count;
	long interval_cs;
	long size;
} ping_args_t;

static uint16_t ping_htons(uint16_t v) {
	return (uint16_t)((v << 8) | (v >> 8));
}

static uint16_t ping_checksum(const uint8_t* data, size_t len) {
	uint32_t sum = 0;
	size_t i = 0;

	for (; i + 1 < len; i += 2) {
		sum += ((uint32_t)data[i] << 8) | data[i + 1];
	}

	if (i < len) {
		sum += (uint32_t)data[i] << 8;
	}

	while (sum >> 16) {
		sum = (sum & 0xffffu) + (sum >> 16);
	}

	return (uint16_t)~sum;
}

static void ping_build(uint8_t* packet, size_t size, uint16_t seq) {
	size_t total = 8 + size;

	memset(packet, 0, total);

	packet[0] = PING_ICMP_ECHO;
	packet[1] = 0;

	uint16_t id = ping_htons(PING_ID);
	uint16_t seqno = ping_htons(seq);

	memcpy(packet + 4, &id, sizeof(id));
	memcpy(packet + 6, &seqno, sizeof(seqno));

	for (size_t i = 8; i < total; i++) {
		packet[i] = (uint8_t)(i - 8);
	}

	uint16_t sum = ping_htons(ping_checksum(packet, total));

	memcpy(packet + 2, &sum, sizeof(sum));
}

static bool ping_receive(net_t* net, uint16_t seq) {
	uint8_t buf[PING_PACKET_MAX];

	for (;;) {
		if (!net_read(net, (char*)buf, sizeof(buf))) {
			return false;
		}

		uint16_t id = (uint16_t)(((uint16_t)buf[4] << 8) | buf[5]);
		uint16_t got = (uint16_t)(((uint16_t)buf[6] << 8) | buf[7]);

		if (buf[0] == PING_ICMP_ECHO_REPLY && id == PING_ID && got == seq) {
			return true;
		}
	}
}

static int ping_parse(int argc, char** argv, ping_args_t* args) {
	args->host = nullptr;
	args->count = PING_DEFAULT_COUNT;
	args->interval_cs = PING_DEFAULT_INTERVAL;
	args->size = PING_DEFAULT_SIZE;

	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];

		if (a[0] != '-' || a[1] == '\0') {
			if (args->host) {
				printf("pcrutils: ping: unexpected argument '%s'\n", a);
				return -1;
			}

			args->host = a;
			continue;
		}

		char opt = a[1];
		const char* value = a[2] ? a + 2 : nullptr;

		if (!value) {
			if (i + 1 >= argc) {
				printf("pcrutils: ping: -%c needs a value\n", opt);
				return -1;
			}

			value = argv[++i];
		}

		bool ok;
		long v = pcr_parse_long(value, &ok);

		if (!ok) {
			printf("pcrutils: ping: '%s' is not a number\n", value);
			return -1;
		}

		switch (opt) {
			case 'c':
				if (v > PING_MAX_COUNT) {
					printf("pcrutils: ping: count '%s' is too big\n", value);
					return -1;
				}

				args->count = v;
				break;
			case 'i':
				if (v > PING_MAX_INTERVAL) {
					printf("pcrutils: ping: interval '%s' is too big\n", value);
					return -1;
				}

				args->interval_cs = v * 100;
				break;
			case 's':
				if (v > PING_MAX_SIZE) {
					printf("pcrutils: ping: size '%s' is too big, at most %d\n", value, PING_MAX_SIZE);
					return -1;
				}

				args->size = v;
				break;
			default:
				printf("pcrutils: ping: invalid option '-%c'\n", opt);
				return -1;
		}
	}

	if (!args->host) {
		printf("pcrutils: ping: missing host\n");
		return -1;
	}

	return 0;
}

int main(int argc, char** argv) {
	if (pcr_help_wanted(argc, argv, HELP)) {
		return 0;
	}

	ping_args_t args;

	if (ping_parse(argc, argv, &args) != 0) {
		return -1;
	}

	char address[DNSD_IP_MAX];
	int rc = dnsd_resolve(args.host, address);

	if (rc != DNSD_OK) {
		printf("pcrutils: ping: %s: %s\n", args.host, dnsd_strerror(rc));
		return -1;
	}

	net_t* net = net_ip_clone();

	if (!net) {
		printf("pcrutils: ping: could not make an ip connection\n");
		return -1;
	}

	if (!net_ip_connect(net, "icmp", address)) {
		printf("pcrutils: ping: could not connect to %s\n", address);
		net_hangup(net);
		return -1;
	}

	uint8_t packet[PING_PACKET_MAX];
	size_t total = 8 + (size_t)args.size;

	long sent = 0;
	long received = 0;
	long min_cs = 0;
	long max_cs = 0;
	long long sum_cs = 0;

	printf("PING %s (%s): %ld data bytes\n", args.host, address, args.size);

	for (long seq = 1; args.count == 0 || seq <= args.count; seq++) {
		long before;

		if (pcr_uptime_centis(&before) != 0) {
			printf("pcrutils: ping: cannot read /dvc/time/uptime\n");
			break;
		}

		ping_build(packet, (size_t)args.size, (uint16_t)seq);

		if (!net_write(net, (const char*)packet, total)) {
			printf("pcrutils: ping: could not send the echo request\n");
			break;
		}

		sent++;

		if (!ping_receive(net, (uint16_t)seq)) {
			printf("pcrutils: ping: could not read the echo reply\n");
			break;
		}

		received++;

		long after;
		if (pcr_uptime_centis(&after) != 0) {
			after = before;
		}

		long rtt = after - before;

		if (rtt < 0) {
			rtt = 0;
		}

		if (received == 1 || rtt < min_cs) {
			min_cs = rtt;
		}

		if (received == 1 || rtt > max_cs) {
			max_cs = rtt;
		}

		sum_cs += rtt;

		printf("%zu bytes from %s: seq=%ld time=%ld ms\n", total, address, seq, rtt * 10);

		if (args.count != 0 && seq >= args.count) {
			break;
		}

		if (args.interval_cs > 0) {
			sleep((int)args.interval_cs);
		}
	}

	printf("--- %s ping statistics ---\n", args.host);

	long loss = sent > 0 ? (sent - received) * 100 / sent : 0;

	printf("%ld packets transmitted, %ld received, %ld%% packet loss\n", sent, received, loss);

	if (received > 0) {
		printf("rtt min/avg/max = %ld/%lld/%ld ms\n", min_cs * 10, (sum_cs / received) * 10, max_cs * 10);
	}

	net_hangup(net);

	return received > 0 ? 0 : -1;
}
