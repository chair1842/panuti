/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KERNEL_RTL8139_H
#define _KERNEL_RTL8139_H

#include <stdbool.h>
#include <stdint.h>
#include <kernel/sched/wait.h>

#define RTL8139_VENDOR_ID 0x10EC
#define RTL8139_DEVICE_ID 0x8139
#define RTL8139_MAX_FRAME 1792

bool rtl8139_init(void);
bool rtl8139_present(void);
const uint8_t* rtl8139_mac(void);
uint16_t rtl8139_io_base(void);

bool rtl8139_send(const void* frame, uint16_t length);
int rtl8139_receive(void* frame, uint16_t capacity);
bool rtl8139_send_arp_request(uint32_t sender_ip, uint32_t target_ip);

uint8_t rtl8139_irq_line(void);
wait_queue_t* rtl8139_rx_waitq(void);

#endif
