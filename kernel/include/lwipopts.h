/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_LWIPOPTS_H
#define _KERNEL_LWIPOPTS_H

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0

#define MEM_ALIGNMENT 4
#define MEM_SIZE (64 * 1024)
#define PBUF_POOL_SIZE 32
#define MEMP_NUM_TCP_SEG 32
#define MEMP_NUM_TCP_PCB 24

#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ETHERNET 1
#define LWIP_ICMP 1
#define LWIP_RAW 1
#define MEMP_NUM_RAW_PCB 24
#define LWIP_UDP 1
#define MEMP_NUM_UDP_PCB 24
#define LWIP_TCP 1
#define LWIP_DHCP 1
#define LWIP_NETIF_STATUS_CALLBACK 1
#define LWIP_DNS 1

#define TCP_MSS 1460
#define TCP_WND (8 * TCP_MSS)
#define TCP_SND_BUF (8 * TCP_MSS)

#define LWIP_STATS 0

#endif
