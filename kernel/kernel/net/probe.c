/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/klog.h>
#include <lwip/dns.h>
#include <lwip/icmp.h>
#include <lwip/inet_chksum.h>
#include <lwip/ip.h>
#include <lwip/pbuf.h>
#include <lwip/raw.h>
#include <lwip/tcp.h>
#include <string.h>
#include "probe.h"

#define PROBE_HOST "example.com"
#define PROBE_PORT 80
#define PROBE_PING_ID 0x5041u
#define PROBE_TIMEOUT 60

static const char probe_request[] = "GET / HTTP/1.0\r\nHost: " PROBE_HOST "\r\n\r\n";

static bool probe_started;
static bool probe_got_status;

static u8_t probe_ping_recv(void* arg, struct raw_pcb* pcb, struct pbuf* p, const ip_addr_t* addr) {
	(void)arg;

	uint8_t first;
	struct icmp_echo_hdr echo;

	if (pbuf_copy_partial(p, &first, 1, 0) != 1) {
		return 0;
	}

	u16_t offset = (u16_t)((first & 0x0F) * 4);
	if (pbuf_copy_partial(p, &echo, sizeof(echo), offset) != sizeof(echo)) {
		return 0;
	}

	if (ICMPH_TYPE(&echo) != ICMP_ER || echo.id != lwip_htons(PROBE_PING_ID)) {
		return 0;
	}

	klog(KLOG_INFO, "net: ping reply from %s\n", ipaddr_ntoa(addr));
	pbuf_free(p);
	raw_remove(pcb);

	return 1;
}

static void probe_ping(const ip_addr_t* target) {
	struct raw_pcb* pcb = raw_new(IP_PROTO_ICMP);
	struct pbuf* p = pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr), PBUF_RAM);
	if (!pcb || !p) {
		klog(KLOG_WARN, "net: ping: out of memory\n");
		if (p) {
			pbuf_free(p);
		}
		
		if (pcb) {
			raw_remove(pcb);
		}
		
		return;
	}

	struct icmp_echo_hdr* echo = p->payload;

	ICMPH_TYPE_SET(echo, ICMP_ECHO);
	ICMPH_CODE_SET(echo, 0);
	echo->id = lwip_htons(PROBE_PING_ID);
	echo->seqno = lwip_htons(1);
	echo->chksum = 0;
	echo->chksum = inet_chksum(echo, sizeof(*echo));

	raw_recv(pcb, probe_ping_recv, nullptr);

	if (raw_sendto(pcb, p, target) != ERR_OK) {
		klog(KLOG_WARN, "net: ping: send failed\n");
		raw_remove(pcb);
	}

	pbuf_free(p);
}

static err_t probe_close(struct tcp_pcb* pcb) {
	tcp_arg(pcb, nullptr);
	tcp_recv(pcb, nullptr);
	tcp_err(pcb, nullptr);
	tcp_poll(pcb, nullptr, 0);

	if (tcp_close(pcb) != ERR_OK) {
		tcp_abort(pcb);
		return ERR_ABRT;
	}

	return ERR_OK;
}

static err_t probe_recv(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t err) {
	(void)arg;
	(void)err;

	if (!p) {
		klog(KLOG_INFO, "net: connection closed by server\n");
		return probe_close(pcb);
	}

	if (!probe_got_status) {
		char line[64];
		u16_t length = pbuf_copy_partial(p, line, sizeof(line) - 1, 0);

		line[length] = '\0';

		for (u16_t i = 0; i < length; i++) {
			if (line[i] == '\r' || line[i] == '\n') {
				line[i] = '\0';
				break;
			}
		}

		klog(KLOG_INFO, "net: %s\n", line);
		probe_got_status = true;
	}

	tcp_recved(pcb, p->tot_len);
	pbuf_free(p);

	return ERR_OK;
}

static void probe_error(void* arg, err_t err) {
	(void)arg;

	klog(KLOG_WARN, "net: TCP error %d\n", (int)err);
}

static err_t probe_timeout(void* arg, struct tcp_pcb* pcb) {
	(void)arg;

	klog(KLOG_WARN, "net: TCP timed out\n");
	tcp_err(pcb, nullptr);
	tcp_abort(pcb);

	return ERR_ABRT;
}

static err_t probe_connected(void* arg, struct tcp_pcb* pcb, err_t err) {
	(void)arg;
	(void)err;

	if (tcp_write(pcb, probe_request, strlen(probe_request), TCP_WRITE_FLAG_COPY) != ERR_OK) {
		klog(KLOG_WARN, "net: TCP write failed\n");
		return probe_close(pcb);
	}

	tcp_output(pcb);

	return ERR_OK;
}

static void probe_connect(const ip_addr_t* addr) {
	struct tcp_pcb* pcb = tcp_new();

	if (!pcb) {
		klog(KLOG_WARN, "net: TCP: out of memory\n");
		return;
	}

	tcp_recv(pcb, probe_recv);
	tcp_err(pcb, probe_error);
	tcp_poll(pcb, probe_timeout, PROBE_TIMEOUT);

	if (tcp_connect(pcb, addr, PROBE_PORT, probe_connected) != ERR_OK) {
		klog(KLOG_WARN, "net: TCP connect failed\n");
		probe_close(pcb);
	}
}

static void probe_found(const char* name, const ip_addr_t* addr, void* arg) {
	(void)arg;

	if (!addr) {
		klog(KLOG_WARN, "net: could not resolve %s\n", name);
		return;
	}

	klog(KLOG_INFO, "net: %s is %s\n", name, ipaddr_ntoa(addr));
	probe_connect(addr);
}

void net_probe(struct netif* netif) {
	if (probe_started) {
		return;
	}

	probe_started = true;

	probe_ping(netif_ip_gw4(netif));

	ip_addr_t addr;
	err_t err = dns_gethostbyname(PROBE_HOST, &addr, probe_found, nullptr);

	if (err == ERR_OK) {
		probe_found(PROBE_HOST, &addr, nullptr);
	} else if (err != ERR_INPROGRESS) {
		klog(KLOG_WARN, "net: DNS lookup failed\n");
	}
}
