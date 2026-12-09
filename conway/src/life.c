/* SPDX-License-Identifier: BSD-3-Clause */

#include <string.h>

#include "life.h"

bool life_is_alive(char c) {
	switch (c) {
		case '#':
		case '*':
		case 'O':
		case 'o':
		case 'X':
		case 'x':
		case '1':
			return true;
		default:
			return false;
	}
}

int life_count(const unsigned char* board, int w, int h) {
	int alive = 0;

	for (int i = 0; i < w * h; i++) {
		alive += board[i] ? 1 : 0;
	}

	return alive;
}

static int neighbours(const unsigned char* board, int x, int y, int w, int h) {
	int count = 0;

	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			if (dx == 0 && dy == 0) {
				continue;
			}

			int nx = (x + dx + w) % w;
			int ny = (y + dy + h) % h;
			count += board[ny * w + nx] ? 1 : 0;
		}
	}

	return count;
}

int life_step(const unsigned char* board, unsigned char* next, int w, int h) {
	int alive = 0;

	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			int n = neighbours(board, x, y, w, h);
			unsigned char live;

			if (board[y * w + x]) {
				live = (n == 2 || n == 3);
			} else {
				live = (n == 3);
			}

			next[y * w + x] = live;
			alive += live;
		}
	}

	return alive;
}

void life_parse(const char* data, size_t len, unsigned char* board, int w, int h) {
	memset(board, 0, (size_t)w * (size_t)h);

	int x = 0;
	int y = 0;

	for (size_t i = 0; i < len; i++) {
		char c = data[i];

		if (c == '\r') {
			continue;
		}

		if (c == '\n') {
			if (++y >= h) {
				break;
			}

			x = 0;
			continue;
		}

		if (y < h && x < w) {
			board[y * w + x] = life_is_alive(c) ? 1 : 0;
		}

		x++;
	}
}

void life_format(const unsigned char* board, char* out, int w, int h) {
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			out[y * (w + 1) + x] = board[y * w + x] ? '#' : '.';
		}

		out[y * (w + 1) + w] = '\n';
	}
}
