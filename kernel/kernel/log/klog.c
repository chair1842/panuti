/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/klog.h>
#include <kernel/kmsg.h>
#include <stdarg.h>
#include <stdio.h>
#include <kernel/serial/uart.h>

#define KLOG_MSG_MAX 256

// uncomment if you are testing and want to see klog
//#define UART_LOGGING

struct msg_sink {
	char buf[KLOG_MSG_MAX];
	size_t len;
};

static void msg_putchar(char c, void *arg) {
	struct msg_sink *s = (struct msg_sink *)arg;
	if (s->len < KLOG_MSG_MAX) {
		s->buf[s->len] = c;
	}
	
	s->len++;
}

void klog(enum klog_level level, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);

	struct msg_sink sink = {
		.len = 0
	};
	
	vfctprintf(msg_putchar, &sink, fmt, args);
	va_end(args);

	size_t body_len = sink.len < KLOG_MSG_MAX ? sink.len : KLOG_MSG_MAX;
	kmsg_push((int)level, sink.buf, body_len);
#ifdef UART_LOGGING
	uart_t* serial = serial_get_port(0);
	if (serial) {
		for (size_t i = 0; i < body_len; i++) {
			if (sink.buf[i] == '\n') {
				while (!uart_tx_ready(serial->base)) {}
				uart_putchar_raw(serial->base, '\r');
			}

			while (!uart_tx_ready(serial->base)) {}
			uart_putchar_raw(serial->base, sink.buf[i]);
		}
	}
#endif
}