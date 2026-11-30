/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "ps2.h"
#include "../../io.h"
#include "../../intpt/handlers/main.h"
#include <kernel/mouse/core.h>
#include <panuti/mouse.h>
#include <stddef.h>
#include <stdint.h>

#define PS2_DATA_PORT 0x60
#define PS2_STATUS_PORT 0x64
#define PS2_COMMAND_PORT 0x64

#define PS2_STATUS_OUTPUT_FULL 0x01
#define PS2_STATUS_INPUT_FULL 0x02

#define PS2_CMD_DISABLE_KEYBOARD 0xAD
#define PS2_CMD_ENABLE_KEYBOARD 0xAE
#define PS2_CMD_DISABLE_MOUSE 0xA7
#define PS2_CMD_ENABLE_MOUSE 0xA8
#define PS2_CMD_READ_CONFIG 0x20
#define PS2_CMD_WRITE_CONFIG 0x60
#define PS2_CMD_WRITE_MOUSE 0xD4

#define PS2_CONFIG_KEYBOARD_IRQ 0x01
#define PS2_CONFIG_MOUSE_IRQ 0x02

#define PS2_MOUSE_RESET 0xFF
#define PS2_MOUSE_SET_RATE 0xF3
#define PS2_MOUSE_GET_ID 0xF2
#define PS2_MOUSE_ENABLE 0xF4
#define PS2_MOUSE_ACK 0xFA
#define PS2_MOUSE_WHEEL_ID 0x03

#define PS2_MOUSE_IRQ_VECTOR 44
#define PS2_MAX_PACKET_LEN 4
#define PS2_PACKET_HEADER 0x08
#define PS2_WAIT_LIMIT 100000U

#define PS2_BUTTON_LEFT 0x01
#define PS2_BUTTON_RIGHT 0x02
#define PS2_BUTTON_MIDDLE 0x04
#define PS2_OVERFLOW_X 0x40
#define PS2_OVERFLOW_Y 0x80

static uint8_t packet[PS2_MAX_PACKET_LEN];
static size_t packet_index;
static size_t packet_len = 3;

static bool ps2_can_write(void) {
	return (inb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_FULL) == 0;
}

static bool ps2_can_read(void) {
	return (inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) != 0;
}

static void ps2_write_command(uint8_t command) {
	for (uint32_t i = 0; i < PS2_WAIT_LIMIT && !ps2_can_write(); i++) {
		iowait();
	}

	outb(PS2_COMMAND_PORT, command);
	iowait();
}

static void ps2_write_data(uint8_t data) {
	for (uint32_t i = 0; i < PS2_WAIT_LIMIT && !ps2_can_write(); i++) {
		iowait();
	}

	outb(PS2_DATA_PORT, data);
	iowait();
}

static int ps2_read_data(void) {
	for (uint32_t i = 0; i < PS2_WAIT_LIMIT; i++) {
		if (ps2_can_read()) {
			return inb(PS2_DATA_PORT);
		}

		iowait();
	}

	return -1;
}

static void ps2_flush_output(void) {
	for (uint32_t i = 0; i < PS2_WAIT_LIMIT && ps2_can_read(); i++) {
		(void)inb(PS2_DATA_PORT);
		iowait();
	}
}

static void ps2_write_mouse(uint8_t data) {
	ps2_write_command(PS2_CMD_WRITE_MOUSE);
	ps2_write_data(data);
}

static void ps2_mouse_detect_wheel(void) {
	static const uint8_t rates[] = {200, 100, 80};

	for (size_t i = 0; i < sizeof(rates) / sizeof(*rates); i++) {
		ps2_write_mouse(PS2_MOUSE_SET_RATE);
		(void)ps2_read_data();
		ps2_write_mouse(rates[i]);
		if (ps2_read_data() != PS2_MOUSE_ACK) {
			return;
		}
	}

	ps2_write_mouse(PS2_MOUSE_GET_ID);
	if (ps2_read_data() != PS2_MOUSE_ACK) {
		return;
	}

	int id = ps2_read_data();
	if (id == PS2_MOUSE_WHEEL_ID) {
		packet_len = PS2_MAX_PACKET_LEN;
	}
}

static void ps2_mouse_setup(void) {
	ps2_write_mouse(PS2_MOUSE_RESET);
	if (ps2_read_data() != PS2_MOUSE_ACK) {
		return;
	}

	(void)ps2_read_data();
	(void)ps2_read_data();

	ps2_mouse_detect_wheel();

	ps2_write_mouse(PS2_MOUSE_ENABLE);
	(void)ps2_read_data();
}

static void ps2_irq12_handler(registers_t* regs) {
	(void)regs;

	uint8_t byte = inb(PS2_DATA_PORT);

	if (packet_index == 0 && (byte == PS2_MOUSE_ACK || (byte & PS2_PACKET_HEADER) == 0)) {
		return;
	}

	packet[packet_index++] = byte;
	if (packet_index < packet_len) {
		return;
	}

	packet_index = 0;

	int8_t dz = (int8_t)(packet[3] & 0x0F);
	if (dz & 0x08) {
		dz = (int8_t)(dz | 0xF0);
	}

	mousepacket_t pkt = {
		.dx = (int8_t)packet[1],
		.dy = (int8_t)packet[2],
		.dz = dz,
		.left = (packet[0] & PS2_BUTTON_LEFT) != 0,
		.right = (packet[0] & PS2_BUTTON_RIGHT) != 0,
		.middle = (packet[0] & PS2_BUTTON_MIDDLE) != 0,
		.x_overflow = (packet[0] & PS2_OVERFLOW_X) != 0,
		.y_overflow = (packet[0] & PS2_OVERFLOW_Y) != 0,
	};

	mouse_core_push(pkt);
}

void mouse_ps2_init(void) {
	packet_index = 0;
	packet_len = 3;

	ps2_write_command(PS2_CMD_DISABLE_KEYBOARD);
	ps2_write_command(PS2_CMD_DISABLE_MOUSE);
	ps2_flush_output();

	ps2_write_command(PS2_CMD_READ_CONFIG);
	int config = ps2_read_data();
	if (config >= 0) {
		ps2_write_command(PS2_CMD_WRITE_CONFIG);
		ps2_write_data((uint8_t)(config | PS2_CONFIG_KEYBOARD_IRQ | PS2_CONFIG_MOUSE_IRQ));
	}

	ps2_write_command(PS2_CMD_ENABLE_MOUSE);
	ps2_mouse_setup();

	ps2_flush_output();
	ps2_write_command(PS2_CMD_ENABLE_KEYBOARD);

	register_handler(PS2_MOUSE_IRQ_VECTOR, ps2_irq12_handler);
}
