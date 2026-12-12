/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#include <panuti/handle.h>
#include <panuti/mmap.h>
#include <panuti/stat.h>
#include <panuti/stream.h>
#include <panuti/syscall/syscallsf.h>
#include "life.h"

#define DEFAULT_STEPS 300
#define DEFAULT_FPS 30
#define MIN_FPS 1
#define MAX_FPS 60

#define DEFAULT_CELL_PX 8
#define MIN_CELL_PX 1
#define MAX_CELL_PX 64

#define ANSI_CLEAR "\033[0m\033[2J\033[H"
#define ANSI_HIDE_CURSOR "\033[?25l"
#define ANSI_NO_WRAP "\033[?7l"
#define ANSI_RESTORE "\033[0m\033[?7h\033[?25h"
#define ANSI_ALIVE "\033[0;92m"
#define ANSI_STATUS "\033[0;37m"
#define CELL_ALIVE "\xE2\x96\x88"
#define PX_ALIVE 0x55FF55

static int board_w = LIFE_W;
static int board_h = LIFE_H;
static size_t board_cells = LIFE_CELLS;

static unsigned char* cur;
static unsigned char* next;
static char* render_buf;

static bool fb_mode;
static int cell_px = DEFAULT_CELL_PX;
static int fb_fd = -1;
static int flip_fd = -1;
static int fb_w;
static int fb_h;
static int fb_pitch;
static int fb_pos[3];
static int fb_size[3];
static unsigned char* fb_prev;
static unsigned char* fb_map;
static size_t fb_map_len;

static const char HELP[] =
	"conway - Conway's Game of Life\n\n"
	"usage:\n"
	"  conway [options]\n\n"
	"options:\n"
	"  -n <steps> - how many steps the simulation runs for (default 300)\n"
	"  -f <fps> - simulation speed, 1-60 (default 60)\n"
	"  -c <px> - cell size in pixels on the framebuffer, 1-64 (default 8)\n"
	"  -t - draw in the terminal even if there is a framebuffer\n"
	"  -s <path> - save the final board state to a file\n"
	"  -p - read the starting board from the in stream\n"
	"  -h - print this help message\n\n"
	"the board fills the framebuffer (or the terminal with -t, or when there is no framebuffer)\n"
	"and wraps around at the edges.\n"
	"without -p it starts from a random state.\n";

// a sink so fctprintf can append straight into the render buffer
typedef struct sink {
	char* p;
	size_t n;
} sink_t;

static void sink_put(char c, void* extra) {
	sink_t* s = (sink_t*)extra;
	s->p[s->n++] = c;
}

static int uptime_read(int fd, long* out) {
	// the handle is a snapshot, seeking back to the start takes a new reading
	if (handle_seek(fd, 0, SEEK_SET) < 0) {
		return -1;
	}

	char buf[32];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	if (n <= 0) {
		return -1;
	}

	long v = 0;
	for (int i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++) {
		v = v * 10 + (long)(buf[i] - '0');
	}

	*out = v;
	return 0;
}

static int frame_wait(int uptime_fd, int fps, long* base, long* acc) {
	*acc += (100L << 8) / fps;
	long ticks = *acc >> 8;
	*acc &= 0xFF;

	long target = *base + ticks;

	for (;;) {
		long now;
		if (uptime_read(uptime_fd, &now) != 0) {
			return -1;
		}

		if (now >= target) {
			break;
		}

		panutisysf_yield();
	}

	*base = target;
	return 0;
}

static size_t ansi_append(char* buf, size_t n, const char* text) {
	while (*text) {
		buf[n++] = *text++;
	}

	return n;
}

static size_t ansi_uint(char* buf, size_t n, unsigned int value) {
	char digits[16];
	size_t len = 0;

	do {
		digits[len++] = (char)('0' + (value % 10));
		value /= 10;
	} while (value != 0 && len < sizeof(digits));

	while (len > 0) {
		buf[n++] = digits[--len];
	}

	return n;
}

static size_t ansi_cursor(char* buf, size_t n, int row, int col) {
	buf[n++] = '\033';
	buf[n++] = '[';
	n = ansi_uint(buf, n, (unsigned int)(row + 1));
	buf[n++] = ';';
	n = ansi_uint(buf, n, (unsigned int)(col + 1));
	buf[n++] = 'H';

	return n;
}

static int read_uint_path(const char* path, int* out) {
	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	char buf[16];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	handle_close(fd);

	if (n <= 0) {
		return -1;
	}

	buf[n] = '\0';

	int value = 0;
	bool seen = false;

	for (int i = 0; i < n; i++) {
		char c = buf[i];

		if (c >= '0' && c <= '9') {
			value = value * 10 + (c - '0');
			seen = true;
		} else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			break;
		} else {
			return -1;
		}
	}

	if (!seen) {
		return -1;
	}

	*out = value;
	return 0;
}

static void read_tty_dim(const char* base, const char* leaf, int* out) {
	char path[160];
	size_t blen = strlen(base);
	size_t llen = strlen(leaf);

	if (blen + 1 + llen + 1 > sizeof(path)) {
		return;
	}

	memcpy(path, base, blen);
	path[blen] = '/';
	memcpy(path + blen + 1, leaf, llen + 1);

	int value = 0;
	if (read_uint_path(path, &value) != 0 || value <= 0) {
		return;
	}

	*out = value;
}

static void read_tty_size(void) {
	char tty_path[128];
	const char* suf = "/tty";
	size_t slen = 4;

	for (int is_out = 1; is_out >= 0; is_out--) {
		tty_path[0] = '\0';

		if (spath(0, is_out, tty_path, sizeof(tty_path)) != 0 || tty_path[0] == '\0') {
			continue;
		}

		size_t tlen = strlen(tty_path);

		if (tlen < slen || strcmp(tty_path + tlen - slen, suf) != 0) {
			continue;
		}

		size_t blen = tlen - slen;

		if (blen >= sizeof(tty_path)) {
			continue;
		}

		char base[128];
		memcpy(base, tty_path, blen);
		base[blen] = '\0';

		int rows = 0;
		int cols = 0;
		read_tty_dim(base, "rows", &rows);
		read_tty_dim(base, "cols", &cols);

		if (cols > 0) {
			board_w = cols;
		}

		if (rows > 1) {
			board_h = rows - 1;
		}

		return;
	}
}

static void render(long gen, long steps, int alive, int fps) {
	size_t n = 0;
	n = ansi_append(render_buf, n, ANSI_HIDE_CURSOR);
	n = ansi_append(render_buf, n, ANSI_ALIVE);

	for (int y = 0; y < board_h; y++) {
		n = ansi_cursor(render_buf, n, y, 0);

		for (int x = 0; x < board_w; x++) {
			if (cur[y * board_w + x]) {
				memcpy(render_buf + n, CELL_ALIVE, sizeof(CELL_ALIVE) - 1);
				n += sizeof(CELL_ALIVE) - 1;
			} else {
				render_buf[n++] = ' ';
			}
		}
	}

	n = ansi_cursor(render_buf, n, board_h, 0);
	n = ansi_append(render_buf, n, ANSI_STATUS);

	size_t status = n;
	sink_t s = { render_buf, n };
	fctprintf(sink_put, &s, "gen %ld/%ld  alive %d  %d fps", gen, steps, alive, fps);
	n = s.n;

	while (n - status < (size_t)board_w) {
		render_buf[n++] = ' ';
	}

	stream_write(0, render_buf, n);
}

static void load_start(void) {
	static char data[8192];

	size_t len = 0;
	while (len < sizeof(data)) {
		int r = stream_read(0, data + len, sizeof(data) - len);
		if (r <= 0) {
			break;
		}
		
		len += (size_t)r;
	}

	life_parse(data, len, cur, board_w, board_h);
}

static int init_random(void) {
	int fd = handle_open("/dvc/random");
	if (fd < 0) {
		return -1;
	}

	size_t want = board_cells;
	size_t got = 0;

	while (got < want) {
		int r = handle_read(fd, cur + got, want - got);
		if (r <= 0) {
			handle_close(fd);
			return -1;
		}

		got += (size_t)r;
	}

	handle_close(fd);

	for (size_t i = 0; i < board_cells; i++) {
		cur[i] = (cur[i] % 100) < 30;
	}

	return 0;
}

static bool write_all(int fd, const char* data, size_t len) {
	size_t off = 0;

	while (off < len) {
		int w = handle_write(fd, data + off, len - off);
		if (w <= 0) {
			return false;
		}

		off += (size_t)w;
	}

	return true;
}

static int fb_setup(void) {
	int w = 0;
	int h = 0;
	int pitch = 0;
	int bpp = 0;
	int pos[3];
	int size[3];

	if (!nexist("/dvc/fb/data") || !nexist("/dvc/fb/flip")) {
		return -1;
	}

	if (
		read_uint_path("/dvc/fb/width", &w) != 0 ||
		read_uint_path("/dvc/fb/height", &h) != 0 ||
		read_uint_path("/dvc/fb/pitch", &pitch) != 0 ||
		read_uint_path("/dvc/fb/bpp", &bpp) != 0 ||
		read_uint_path("/dvc/fb/red_pos", &pos[0]) != 0 ||
		read_uint_path("/dvc/fb/green_pos", &pos[1]) != 0 ||
		read_uint_path("/dvc/fb/blue_pos", &pos[2]) != 0 ||
		read_uint_path("/dvc/fb/red_size", &size[0]) != 0 ||
		read_uint_path("/dvc/fb/green_size", &size[1]) != 0 ||
		read_uint_path("/dvc/fb/blue_size", &size[2]) != 0
	) {
		return -1;
	}

	if (bpp != 32 || w <= 0 || h <= 0 || pitch < w * 4) {
		return -1;
	}

	for (int i = 0; i < 3; i++) {
		if (size[i] < 1 || size[i] > 8 || pos[i] < 0 || pos[i] + size[i] > 32) {
			return -1;
		}
	}

	if (w / cell_px < 1 || h / cell_px < 1) {
		return -1;
	}

	if ((uint64_t)pitch * (uint64_t)h > MMAPAN_MAX) {
		return -1;
	}

	fb_w = w;
	fb_h = h;
	fb_pitch = pitch;

	for (int i = 0; i < 3; i++) {
		fb_pos[i] = pos[i];
		fb_size[i] = size[i];
	}

	board_w = w / cell_px;
	board_h = h / cell_px;
	return 0;
}

static uint32_t fb_pack(uint32_t rgb) {
	uint32_t r = (rgb >> 16) & 0xFF;
	uint32_t g = (rgb >> 8) & 0xFF;
	uint32_t b = rgb & 0xFF;

	return ((r >> (8 - fb_size[0])) << fb_pos[0]) | ((g >> (8 - fb_size[1])) << fb_pos[1]) | ((b >> (8 - fb_size[2])) << fb_pos[2]);
}

static void fb_end(void) {
	if (fb_map) {
		munmap(fb_map, fb_map_len);
		fb_map = NULL;
		fb_map_len = 0;
	}

	if (flip_fd >= 0) {
		handle_close(flip_fd);
		flip_fd = -1;
	}

	if (fb_fd >= 0) {
		handle_close(fb_fd);
		fb_fd = -1;
	}

	free(fb_prev);
	fb_prev = NULL;
}

static int fb_begin(void) {
	size_t map_len = (size_t)fb_pitch * (size_t)fb_h;

	fb_prev = calloc(board_cells, 1);
	if (!fb_prev) {
		fb_end();
		return -1;
	}

	fb_fd = handle_open("/dvc/fb/data");
	if (fb_fd < 0) {
		fb_end();
		return -1;
	}

	mmap_fd_t args = {
		.flag = MMAPF_SHARED,
		.fd = fb_fd,
		.offset = 0,
	};

	int32_t addr = mmapf(map_len, MMAPAN_PROT_READ | MMAPAN_PROT_WRITE, NULL, &args);
	if (addr < 0) {
		fb_end();
		return -1;
	}

	fb_map = (unsigned char*)(uintptr_t)addr;
	fb_map_len = map_len;

	flip_fd = handle_open("/dvc/fb/flip");
	if (flip_fd < 0) {
		fb_end();
		return -1;
	}

	memset(fb_map, 0, map_len);
	activate(flip_fd);
	return 0;
}

static void render_fb(void) {
	uint32_t alive = fb_pack(PX_ALIVE);

	for (int by = 0; by < board_h; by++) {
		const unsigned char* row = cur + (size_t)by * (size_t)board_w;
		unsigned char* seen = fb_prev + (size_t)by * (size_t)board_w;

		if (memcmp(row, seen, (size_t)board_w) == 0) {
			continue;
		}

		int y = by * cell_px;
		uint32_t* line = (uint32_t*)(fb_map + (size_t)y * (size_t)fb_pitch);

		for (int x = 0; x < board_w; x++) {
			for (int px = 0; px < cell_px; px++) {
				line[x * cell_px + px] = row[x] ? alive : 0;
			}
		}

		for (int r = 1; r < cell_px && y + r < fb_h; r++) {
			memcpy(fb_map + (size_t)(y + r) * (size_t)fb_pitch, line, (size_t)fb_pitch);
		}

		memcpy(seen, row, (size_t)board_w);
	}

	activate(flip_fd);
}

static int save_state(const char* path) {
	if (!nexist(path)) {
		if (panutisysf_mkfile(path) < 0) {
			return -1;
		}
	}

	int fd = handle_open(path);
	if (fd < 0) {
		return -1;
	}

	uint64_t zero = 0;
	if (panutisysf_resize(fd, &zero) < 0) {
		handle_close(fd);
		return -1;
	}

	size_t text_len = (size_t)board_h * ((size_t)board_w + 1);
	char* text = malloc(text_len);
	if (!text) {
		handle_close(fd);
		return -1;
	}

	life_format(cur, text, board_w, board_h);

	bool ok = write_all(fd, text, text_len);
	free(text);

	handle_close(fd);
	return ok ? 0 : -1;
}

static void draw(long gen, long steps, int alive, int fps) {
	if (fb_mode) {
		render_fb();
	} else {
		render(gen, steps, alive, fps);
	}
}

static bool parse_long(const char* text, long* out) {
	if (*text == '\0') {
		return false;
	}

	long v = 0;

	for (const char* p = text; *p; p++) {
		if (*p < '0' || *p > '9') {
			return false;
		}

		v = v * 10 + (*p - '0');
	}

	*out = v;
	return true;
}

int main(int argc, char** argv) {
	long steps = DEFAULT_STEPS;
	int fps = DEFAULT_FPS;
	const char* save_path = NULL;
	bool use_start = false;
	bool force_text = false;

	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];

		if (strcmp(a, "-h") == 0) {
			printf("%s", HELP);
			return 0;
		} else if (strcmp(a, "-p") == 0) {
			use_start = true;
		} else if (strcmp(a, "-n") == 0) {
			if (i + 1 >= argc || !parse_long(argv[++i], &steps)) {
				printf("conway: -n needs a whole number of steps\n");
				return -1;
			}
		} else if (strcmp(a, "-f") == 0) {
			long f;

			if (i + 1 >= argc || !parse_long(argv[++i], &f)) {
				printf("conway: -f needs a whole number of frames\n");
				return -1;
			}

			if (f < MIN_FPS || f > MAX_FPS) {
				printf("conway: fps must be between %d and %d\n", MIN_FPS, MAX_FPS);
				return -1;
			}

			fps = (int)f;
		} else if (strcmp(a, "-t") == 0) {
			force_text = true;
		} else if (strcmp(a, "-c") == 0) {
			long c;

			if (i + 1 >= argc || !parse_long(argv[++i], &c)) {
				printf("conway: -c needs a whole number of pixels\n");
				return -1;
			}

			if (c < MIN_CELL_PX || c > MAX_CELL_PX) {
				printf("conway: cell size must be between %d and %d\n", MIN_CELL_PX, MAX_CELL_PX);
				return -1;
			}

			cell_px = (int)c;
		} else if (strcmp(a, "-s") == 0) {
			if (i + 1 >= argc) {
				printf("conway: -s needs a path\n");
				return -1;
			}

			save_path = argv[++i];
		} else {
			printf("conway: unknown argument '%s'\n", a);
			printf("%s", HELP);
			return -1;
		}
	}

	if (!force_text && fb_setup() == 0) {
		fb_mode = true;
	} else {
		read_tty_size();
	}

	board_cells = (size_t)board_w * (size_t)board_h;
	cur = malloc(board_cells);
	next = malloc(board_cells);
	render_buf = malloc(((size_t)board_h + 1) * (16 + (size_t)board_w * 3) + 512);

	if (!cur || !next || !render_buf) {
		printf("conway: out of memory\n");
		free(cur);
		free(next);
		free(render_buf);
		return -1;
	}

	if (use_start) {
		load_start();
	} else if (init_random() != 0) {
		printf("conway: cannot read /dvc/random\n");
		free(cur);
		free(next);
		free(render_buf);
		return -1;
	}

	int uptime_fd = handle_open("/dvc/time/uptime");
	if (uptime_fd < 0) {
		printf("conway: cannot read /dvc/time/uptime\n");
		free(cur);
		free(next);
		free(render_buf);
		return -1;
	}

	long base;
	if (uptime_read(uptime_fd, &base) != 0) {
		printf("conway: cannot read /dvc/time/uptime\n");
		handle_close(uptime_fd);
		free(cur);
		free(next);
		free(render_buf);
		return -1;
	}

	int alive = life_count(cur, board_w, board_h);

	if (fb_mode) {
		if (fb_begin() != 0) {
			printf("conway: cannot take the framebuffer, is something else using it?\n");
			handle_close(uptime_fd);
			free(cur);
			free(next);
			free(render_buf);
			return -1;
		}
	} else {
		printf(ANSI_CLEAR);
		stream_write(0, ANSI_NO_WRAP, sizeof(ANSI_NO_WRAP) - 1);
	}

	long acc = 0;
	draw(0, steps, alive, fps);

	for (long gen = 1; gen <= steps; gen++) {
		if (frame_wait(uptime_fd, fps, &base, &acc) != 0) {
			break;
		}

		alive = life_step(cur, next, board_w, board_h);
		memcpy(cur, next, board_cells);
		draw(gen, steps, alive, fps);
	}

	handle_close(uptime_fd);

	if (fb_mode) {
		fb_end();
	}

	if (save_path && save_state(save_path) != 0) {
		printf("conway: could not save to '%s'\n", save_path);
	}

	if (!fb_mode) {
		stream_write(0, ANSI_RESTORE, sizeof(ANSI_RESTORE) - 1);
		printf(ANSI_CLEAR);
	}

	printf("conway: ran %ld steps, %d cells alive\n", steps, alive);

	free(cur);
	free(next);
	free(render_buf);

	return 0;
}
