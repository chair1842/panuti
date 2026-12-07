/* SPDX-License-Identifier: BSD-3-Clause */

// demo - a 3 minute audio/visual demo for Panuti (PC speaker + framebuffer)
//
// built to run as the init program: it assumes no shell, no mounted
// filesystem and no stdio. It only touches the kernel-provided
// /dvc/beepr and /dvc/fb/* nodes, never prints, and never returns.
// If the framebuffer or the speaker is missing it plays whatever it can.
// When the 3 minutes are up it goes quiet and sleeps forever.
//
// time is tick based: the demo keeps its own tick counter (1 tick = 1 cs,
// the 100 Hz PIT tick) and adds FRAME_TICKS to it every frame. Each frame is
// padded to FRAME_TICKS by spinning on the CPU's cycle counter (rdtsc), which
// is calibrated once at startup against /dvc/time/uptime (the only clock syscall).
// If calibration fails it falls back to sleep(FRAME_TICKS). A frame that takes
// longer than FRAME_TICKS is not padded, so on a slow machine the whole demo,
// music included, just plays slower.
//
// timeline (125 bpm, 16 steps per bar, 1.92 s per bar):
//   0:00 intro rings + title    0:15 plasma      0:46 kaleidoscope
//   1:17 rotozoomer             1:48 interference 2:19 everything at once
//   2:50 outro, fade out at 2:58, done at 3:00

#include <stdint.h>
#include <string.h>

#include <panuti/handle.h>
#include <panuti/process.h>
#include <panuti/syscall/syscallsf.h>

#define DEMO_CS 18000L
#define STEP_CS 12
#define FRAME_TICKS 3 // ticks (cs) the demo advances and sleeps per frame
#define BAR_STEPS 16
#define BAR_CS (STEP_CS * BAR_STEPS)

#define CELL 8
#define MAX_W 2048
#define MAX_PITCH (MAX_W * 4)
#define NSCENES 7

// first bar of each scene
static const int scene_bar[NSCENES] = { 0, 8, 24, 40, 56, 72, 88 };
static const int scene_hue[NSCENES] = { 170, 0, 60, 110, 200, 30, 170 };
static const char* const scene_name[NSCENES] = {
	"", "PLASMA", "KALEIDOSCOPE", "ROTOZOOM", "INTERFERENCE", "ALL TOGETHER", ""
};

// 5x7 uppercase font, one byte per row, bit 4 = leftmost pixel
static const uint8_t font[26][7] = {
	{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
	{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
	{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
	{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
	{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
	{0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
	{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
	{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
	{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
	{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
	{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
	{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
	{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
};

// ---------------------------------------------------------------- state

static int beep_fd = -1, data_fd = -1, flip_fd = -1;
static int audio_ok, video_ok;
static int cur_hz;

static uint32_t fb_w, fb_h, fb_pitch;
static uint32_t rp, rs, gp, gs, bp, bs;
static int cw, ch; // size of the frame in cells

static int sine[256];             // -128..127, 256 steps per cycle
static uint32_t pal[258];         // 0..255 palette, 256 white, 257 black
static uint32_t row[MAX_W];       // one scanline
static uint16_t idxrow[MAX_W / CELL + 2];
static int cxs[3], cys[3];        // interference centers for the current frame

typedef struct {
	const char* s;
	int scale, x, y;
} text_t;

static text_t texts[2];
static int ntexts;

// ---------------------------------------------------------------- time

static int scene_of(int bar) {
	for (int i = NSCENES - 1; i > 0; i--) {
		if (bar >= scene_bar[i]) {
			return i;
		}
	}
	return 0;
}

// ---------------------------------------------------------------- cpu ticks

#ifndef DEMO_RDTSC
static inline uint32_t demo_rdtsc(void) {
	uint32_t lo, hi;
	__asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
	(void)hi;
	return lo;
}
#define DEMO_RDTSC() demo_rdtsc()
#endif

static uint32_t spin_cycles; // cycles in one frame; 0 = no usable TSC

// /dvc/time/uptime is a snapshot taken when it is opened, so every read reopens it
static long uptime_cs(void) {
	static long last;

	int fd = handle_open("/dvc/time/uptime");
	if (fd < 0) {
		return last;
	}

	char buf[32];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	handle_close(fd);

	if (n > 0) {
		long v = 0;
		for (int i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++) {
			v = v * 10 + (buf[i] - '0');
		}
		last = v;
	}

	return last;
}

// time 30 PIT ticks against the cycle counter to learn cycles per tick
static void calibrate_tsc(void) {
	long s = uptime_cs();
	long a = s;
	for (int i = 0; i < 4000000 && (a = uptime_cs()) == s; i++) {
	}
	if (a == s) {
		return;
	}

	uint32_t c0 = DEMO_RDTSC();
	long b = a;
	for (int i = 0; i < 4000000 && (b = uptime_cs()) < a + 30; i++) {
	}
	uint32_t c1 = DEMO_RDTSC();
	if (b < a + 30) {
		return;
	}

	uint32_t per_tick = (c1 - c0) / (uint32_t)(b - a);
	if (per_tick < 100000u || per_tick > 40000000u) { // 10 MHz .. 4 GHz
		return;
	}

	spin_cycles = per_tick * FRAME_TICKS;
}

// ---------------------------------------------------------------- sound

static int note_hz(int n) { // n is a midi note number, 60 = middle C
	static const int tab[12] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494 };
	int oct = n / 12 - 5;
	int f = tab[n % 12];
	return oct >= 0 ? f << oct : f >> -oct;
}

static void tone(int hz) {
	if (!audio_ok || hz == cur_hz) {
		return;
	}

	if (hz <= 0) {
		// the speaker stops when the handle is closed
		if (beep_fd >= 0) {
			handle_close(beep_fd);
			beep_fd = -1;
		}
		cur_hz = 0;
		return;
	}

	if (beep_fd < 0) {
		beep_fd = handle_open("/dvc/beepr");
		if (beep_fd < 0) {
			audio_ok = 0;
			return;
		}
	}

	char b[12];
	int n = 0;
	for (int div = 1000000; div > 0; div /= 10) {
		if (hz >= div || n > 0) {
			b[n++] = (char)('0' + (hz / div) % 10);
		}
	}
	b[n++] = '\n';

	if (handle_write(beep_fd, b, (size_t)n) != n) {
		handle_close(beep_fd);
		beep_fd = -1;
		audio_ok = 0;
		cur_hz = 0;
		return;
	}

	cur_hz = hz;
}

// one monophonic voice: a chord progression (Am F C G) played as arpeggios,
// with a different arrangement per scene
static void audio_update(long t) {
	if (!audio_ok) {
		return;
	}

	static const int roots[4] = { 45, 41, 48, 43 };
	static const int thirds[4] = { 3, 4, 4, 4 };
	static const int pat[8] = { 0, 1, 2, 3, 2, 1, 2, 3 };
	static const int penta[5] = { 0, 3, 5, 7, 10 };

	const long step = t / STEP_CS;
	const int ph = (int)(t % STEP_CS);
	const int bar = (int)(step / BAR_STEPS);
	const int s = (int)(step % BAR_STEPS);
	const int sc = scene_of(bar);
	const int c = bar & 3;
	const int root = roots[c];
	const int tones[4] = { 0, thirds[c], 7, 12 };

	int note = -1;
	int gate = 9; // centiseconds of each step the note sounds for

	switch (sc) {
		case 0: // intro: pulsing drone, pings after a few bars
			if ((s & 7) < 6) {
				note = root + 12;
				gate = STEP_CS;
			} else if (bar >= 4 && (s & 7) == 6) {
				note = root + 36;
				gate = 4;
			}
			break;
		case 1: // plain arpeggio
			note = root + 24 + tones[s & 3];
			break;
		case 2: // bass on the beat, arpeggio between
			if ((s & 3) == 0) {
				note = root + 12;
				gate = 11;
			} else {
				note = root + 24 + tones[pat[s & 7]];
			}
			break;
		case 3: // up and down arpeggio, bass on 1 and 3
			if ((s & 7) == 0) {
				note = root + 12;
				gate = 11;
			} else {
				note = root + 24 + tones[pat[s & 7]];
			}
			break;
		case 4: // octave bouncing, a pentatonic lead every fourth bar
			if (c == 3) {
				note = 69 + penta[(s * 3 + bar) % 5];
				gate = 10;
			} else if ((s & 7) == 0) {
				note = root + 12;
				gate = 11;
			} else {
				note = root + 24 + tones[pat[s & 7]] + ((s & 1) ? 12 : 0);
			}
			break;
		case 5: // oom-pah bass and high arpeggio, lead on odd bars
			if (bar & 1) {
				note = 69 + penta[(s * 2 + bar) % 5];
				gate = 10;
			} else if ((s & 1) == 0) {
				note = root + 12;
				gate = 8;
			} else {
				note = root + 36 + tones[pat[(s >> 1) & 7]];
				gate = 7;
			}
			break;
		default: // outro: slow held arpeggio
			if ((s & 3) < 3) {
				note = root + 24 + tones[(s >> 2) & 3];
				gate = STEP_CS;
			}
			break;
	}

	if (t >= DEMO_CS - 100) {
		note = -1; // a second of silence before the end
	}

	tone((note >= 0 && ph < gate) ? note_hz(note) : 0);
}

// ---------------------------------------------------------------- video

static uint32_t pack(int r, int g, int b) {
	return (((uint32_t)r >> (8 - rs)) << rp) | (((uint32_t)g >> (8 - gs)) << gp)
	     | (((uint32_t)b >> (8 - bs)) << bp);
}

static void build_pal(int hue, int fade, int flash) {
	for (int i = 0; i < 256; i++) {
		int light = 64 + ((sine[(i * 2) & 255] + 128) * 3) / 4 + flash;
		if (light > 255) {
			light = 255;
		}

		int r = ((sine[(i + hue) & 255] + 128) * light) >> 8;
		int g = ((sine[(i + hue + 80) & 255] + 128) * light) >> 8;
		int b = ((sine[(i + hue + 160) & 255] + 128) * light) >> 8;
		pal[i] = pack((r * fade) >> 8, (g * fade) >> 8, (b * fade) >> 8);
	}

	int w = (255 * fade) >> 8;
	pal[256] = pack(w, w, w);
	pal[257] = 0;
}

static int text_px(const text_t* tx, int cx, int cy) {
	int ry = cy - tx->y;
	int rx = cx - tx->x;
	if (rx < 0 || ry < 0) {
		return 0;
	}

	int gy = ry / tx->scale;
	int gx = rx / tx->scale;
	int col = gx % 6;
	int ci = gx / 6;
	if (gy >= 7 || col >= 5) {
		return 0;
	}

	char c = 0;
	for (int i = 0; i <= ci; i++) { // stop at the terminator instead of reading past it
		c = tx->s[i];
		if (c == 0) {
			return 0;
		}
	}

	if (c < 'A' || c > 'Z') {
		return 0;
	}
	return (font[c - 'A'][gy] >> (4 - col)) & 1;
}

static int fit_scale(const char* s, int maxs) {
	int sc = cw / ((int)strlen(s) * 6);
	if (sc > maxs) {
		sc = maxs;
	}
	return sc < 1 ? 1 : sc;
}

static void add_text(const char* s, int scale, int y) {
	int n = (int)strlen(s);
	texts[ntexts].s = s;
	texts[ntexts].scale = scale;
	texts[ntexts].x = (cw - (n * 6 - 1) * scale) / 2;
	texts[ntexts].y = y;
	ntexts++;
}

// palette index for one cell; tt is centiseconds since the scene began
static int cell_idx(int sc, int cx, int cy, int tt) {
	const int dx = cx - cw / 2;
	const int dy = cy - ch / 2;
	const int p = tt >> 1;

	int ax = dx < 0 ? -dx : dx;
	int ay = dy < 0 ? -dy : dy;
	if (ay > ax) {
		int tmp = ax;
		ax = ay;
		ay = tmp;
	}

	switch (sc) {
		case 1: { // plasma
			int v = sine[(cx * 10 + p * 3) & 255] + sine[(cy * 14 - p * 2) & 255]
			      + sine[((cx + cy) * 6 + p) & 255]
			      + sine[((dx * dx + dy * dy) / 12 + p * 2) & 255];
			return ((v >> 2) + 128 + p) & 255;
		}
		case 2: { // kaleidoscope: folded xor texture plus rings
			int zoom = 2 + ((sine[(p >> 1) & 255] + 128) >> 6);
			unsigned u = (unsigned)(ax * zoom * 2 + p);
			unsigned v = (unsigned)(ay * zoom * 2 - p);
			return (int)(((u ^ v) + (unsigned)((ax * ax + ay * ay) >> 3) + (unsigned)(p * 2)) & 255u);
		}
		case 3: { // rotozoomer on an xor texture
			int a = (tt / 3) & 255;
			int ca = sine[(a + 64) & 255];
			int sa = sine[a];
			int zs = 3 + ((sine[(tt / 7) & 255] + 128) >> 5);
			int u = ((dx * ca - dy * sa) >> 7) * zs;
			int v = ((dx * sa + dy * ca) >> 7) * zs;
			return (((u >> 1) ^ (v >> 1)) + p) & 255;
		}
		case 4: { // three orbiting ring sources
			int v = 0;
			for (int i = 0; i < 3; i++) {
				int ex = cx - cxs[i];
				int ey = cy - cys[i];
				v += sine[((ex * ex + ey * ey) >> 4) & 255];
			}
			return ((v >> 2) + 128 + p) & 255;
		}
		case 5: { // folded plasma
			int v = sine[(ax * 6 + p * 5) & 255] + sine[(ay * 9 - p * 4) & 255]
			      + sine[((ax + ay) * 5 + p * 2) & 255]
			      + sine[((ax * ax + ay * ay) / 10 + p * 4) & 255];
			return ((v >> 2) + 128 + p * 2) & 255;
		}
		default: // intro and outro: slow rings
			return (((dx * dx + dy * dy) >> 3) - p * 2) & 255;
	}
}

static int write_all(int fd, const void* data, size_t len) {
	size_t off = 0;
	while (off < len) {
		int w = handle_write(fd, (const uint8_t*)data + off, len - off);
		if (w <= 0) {
			return -1;
		}
		off += (size_t)w;
	}
	return 0;
}

static void render_frame(long t) {
	const int bar = (int)(t / BAR_CS);
	const int sc = scene_of(bar);
	const int tt = (int)(t - (long)scene_bar[sc] * BAR_CS);

	// global fade in and out
	int fade = 256;
	if (t < 150) {
		fade = (int)(t * 256 / 150);
	} else if (t > DEMO_CS - 200) {
		fade = (int)((DEMO_CS - t) * 256 / 200);
	}
	if (fade < 0) {
		fade = 0;
	}

	// beat flash in the busy scenes
	int flash = 0;
	if (sc >= 2 && sc <= 5) {
		int pb = (int)(t % (STEP_CS * 4));
		if (pb < 24) {
			flash = (24 - pb) * 4;
		}
	}

	build_pal(scene_hue[sc], fade, flash);

	for (int i = 0; i < 3; i++) {
		cxs[i] = cw / 2 + ((sine[(tt / 3 + i * 85) & 255] * (cw / 3)) >> 7);
		cys[i] = ch / 2 + ((sine[(tt / 4 + i * 85 + 64) & 255] * (ch / 3)) >> 7);
	}

	// text for this scene
	ntexts = 0;
	if (sc == 0 || sc == 6) {
		int ts = fit_scale("PANUTI", 4);
		const char* cap = (sc == 0) ? "A HOBBY OS" : "THANK YOU";
		int cs = fit_scale(cap, 2);
		int ty = (ch - (7 * ts + 4 + 7 * cs)) / 2;
		add_text("PANUTI", ts, ty);
		if (sc == 6 || tt >= 300) {
			add_text(cap, cs, ty + 7 * ts + 4);
		}
	} else if (tt < 700) {
		int cs = fit_scale(scene_name[sc], 2);
		add_text(scene_name[sc], cs, ch - 7 * cs - 5);
	}

	handle_seek(data_fd, 0, 0);

	for (int cy = 0; cy < ch; cy++) {
		for (int cx = 0; cx < cw; cx++) {
			int idx = cell_idx(sc, cx, cy, tt);

			for (int i = 0; i < ntexts; i++) {
				if (text_px(&texts[i], cx, cy)) {
					idx = 256;
					break;
				}
				if (text_px(&texts[i], cx - 1, cy - 1)) {
					idx = 257;
				}
			}

			idxrow[cx] = (uint16_t)idx;
		}

		for (uint32_t x = 0, c = 0, n = 0; x < fb_w; x++) {
			row[x] = pal[idxrow[c]];
			if (++n == CELL) {
				n = 0;
				c++;
			}
		}

		uint32_t lines = fb_h - (uint32_t)cy * CELL;
		if (lines > CELL) {
			lines = CELL;
		}
		for (uint32_t l = 0; l < lines; l++) {
			if (write_all(data_fd, row, fb_pitch) != 0) {
				video_ok = 0;
				return;
			}
		}
	}

	activate(flip_fd);
}

static void blank_frame(void) {
	memset(row, 0, sizeof(row));
	handle_seek(data_fd, 0, 0);
	for (uint32_t y = 0; y < fb_h; y++) {
		if (write_all(data_fd, row, fb_pitch) != 0) {
			return;
		}
	}
	activate(flip_fd);
}

static uint32_t fb_value(const char* name) {
	char path[48] = "/dvc/fb/";
	strcat(path, name);

	int fd = handle_open(path);
	if (fd < 0) {
		return 0;
	}

	char buf[32];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	handle_close(fd);

	uint32_t v = 0;
	for (int i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++) {
		v = v * 10 + (uint32_t)(buf[i] - '0');
	}
	return v;
}

static void video_init(void) {
	fb_w = fb_value("width");
	fb_h = fb_value("height");
	fb_pitch = fb_value("pitch");
	rp = fb_value("red_pos");
	rs = fb_value("red_size");
	gp = fb_value("green_pos");
	gs = fb_value("green_size");
	bp = fb_value("blue_pos");
	bs = fb_value("blue_size");

	if (fb_value("bpp") != 32 || rs == 0 || rs > 8 || gs == 0 || gs > 8 || bs == 0 || bs > 8) {
		return;
	}
	if (fb_w == 0 || fb_h == 0 || fb_w > MAX_W || fb_pitch < fb_w * 4 || fb_pitch > MAX_PITCH) {
		return;
	}

	data_fd = handle_open("/dvc/fb/data");
	if (data_fd < 0) {
		return;
	}

	flip_fd = handle_open("/dvc/fb/flip");
	if (flip_fd < 0) {
		handle_close(data_fd);
		return;
	}

	cw = (int)((fb_w + CELL - 1) / CELL);
	ch = (int)((fb_h + CELL - 1) / CELL);
	video_ok = 1;
}

// ---------------------------------------------------------------- main

int main(void) {
	for (int i = 0; i < 256; i++) {
		sine[i] = (i < 128) ? (i * (128 - i)) >> 5 : -(((i - 128) * (256 - i)) >> 5);
	}

	int bfd = handle_open("/dvc/beepr");
	if (bfd >= 0) {
		handle_close(bfd); // opening is silent, closing makes sure of it
		audio_ok = 1;
	}

	video_init();
	calibrate_tsc();

	for (long t = 0; t < DEMO_CS; t += FRAME_TICKS) {
		uint32_t start = DEMO_RDTSC();

		audio_update(t);

		if (video_ok) {
			render_frame(t);
		}

		if (spin_cycles) {
			// spin on the cycle counter until the frame's ticks are used up
			while ((uint32_t)(DEMO_RDTSC() - start) < spin_cycles) {
			}
		} else {
			sleep(FRAME_TICKS);
		}
	}

	tone(0);
	if (video_ok) {
		blank_frame();
	}

	// init must never exit
	for (;;) {
		sleep(1000);
	}
}