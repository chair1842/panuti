/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <kernel/memman/slab.h>

#include <kernel/fb/fb.h>
#include <kernel/fb/dvc.h>
#include <kernel/fbcon/font.h>
#include <kernel/fbcon/fbcon.h>
#include <kernel/beepr.h>

static int fbcon_cols;
static int fbcon_rows;
static int fbcon_row;
static int fbcon_col;
static uint32_t fbcon_fg;
static uint32_t fbcon_bg;
static uint32_t fbcon_default_fg;
static uint32_t fbcon_default_bg;

#define ESC_BYTE 0x1B
#define UTF8_REPLACEMENT 0xFFFDu
#define CSI_MAX_PARAMS 8

typedef enum {
	ESC_IDLE = 0,
	ESC_PREFIX,
	ESC_CSI,
} esc_state_t;

typedef struct {
	uint32_t cp;
	uint32_t fg;
	uint32_t bg;
} fbcon_cell_t;

static esc_state_t esc_state = ESC_IDLE;
static uint8_t fbcon_scroll_wrap = 1;
static uint32_t utf8_cp;
static uint32_t utf8_min;
static uint8_t utf8_need;
static uint8_t fbcon_cursor_visible = 1;
static uint8_t fbcon_cursor_drawn = 0;
static int fbcon_cursor_col = 0;
static int fbcon_cursor_row = 0;
static uint32_t* fbcon_cursor_underlay;
static size_t fbcon_cursor_underlay_width;
static size_t fbcon_cursor_underlay_height;

static fbcon_cell_t* fbcon_shadow;

static int csi_params[CSI_MAX_PARAMS];
static uint8_t csi_param_count;
static int csi_current;
static uint8_t csi_has_current;
static uint8_t csi_private;

static int cell_w_px(void) {
	int w = fbcon_font_getmetrics().cell_w;
	return w > 0 ? w : 8;
}

static int cell_h_px(void) {
	int h = fbcon_font_getmetrics().cell_h;
	return h > 0 ? h : 16;
}

static int xoff_px(void) {
	return fbcon_font_getmetrics().xoff;
}

static int yoff_px(void) {
	return fbcon_font_getmetrics().yoff;
}

static int dirty_x0;
static int dirty_x1;
static int dirty_y0;
static int dirty_y1;

static uint8_t fbcon_batching;

static void fbcon_mark_dirty(int x, int y, int w, int h) {
	if (x < 0) {
		w += x;
		x = 0;
	}

	if (y < 0) {
		h += y;
		y = 0;
	}

	if (x + w > (int)kernel_fb.width) {
		w = (int)kernel_fb.width - x;
	}

	if (y + h > (int)kernel_fb.height) {
		h = (int)kernel_fb.height - y;
	}

	if (w <= 0 || h <= 0) {
		return;
	}

	if (dirty_x1 <= dirty_x0 || dirty_y1 <= dirty_y0) {
		dirty_x0 = x;
		dirty_x1 = x + w;
		dirty_y0 = y;
		dirty_y1 = y + h;
		return;
	}

	if (x < dirty_x0) {
		dirty_x0 = x;
	}

	if (x + w > dirty_x1) {
		dirty_x1 = x + w;
	}

	if (y < dirty_y0) {
		dirty_y0 = y;
	}

	if (y + h > dirty_y1) {
		dirty_y1 = y + h;
	}
}

static void fbcon_mark_cell(int col, int row) {
	fbcon_mark_dirty(
		xoff_px() + col * cell_w_px(),
		yoff_px() + row * cell_h_px(),
		cell_w_px(),
		cell_h_px()
	);
}

static void fbcon_commit(void) {
	if (!fbcon_batching) {
		fbcon_flip();
	}
}

static fbcon_cell_t fbcon_cell_key(uint32_t cp, uint32_t fg, uint32_t bg) {
	fbcon_cell_t key;
	if (cp == 0) {
		cp = ' ';
	}

	key.cp = cp;
	key.fg = cp == ' ' ? 0 : (fg & 0x00FFFFFFu);
	key.bg = bg & 0x00FFFFFFu;
	return key;
}

static fbcon_cell_t* fbcon_shadow_at(int col, int row) {
	if (
		!fbcon_shadow ||
		col < 0 ||
		col >= fbcon_cols ||
		row < 0 ||
		row >= fbcon_rows
	) {
		return NULL;
	}

	return &fbcon_shadow[(size_t)row * (size_t)fbcon_cols + (size_t)col];
}

static void fbcon_shadow_blank_row(int row) {
	if (!fbcon_shadow || row < 0 || row >= fbcon_rows) {
		return;
	}

	fbcon_cell_t blank = fbcon_cell_key(' ', fbcon_fg, fbcon_bg);
	for (int x = 0; x < fbcon_cols; x++) {
		fbcon_shadow[(size_t)row * (size_t)fbcon_cols + (size_t)x] = blank;
	}
}

static void fbcon_shadow_reset(void) {
	for (int y = 0; y < fbcon_rows; y++) {
		fbcon_shadow_blank_row(y);
	}
}

static void fbcon_draw_cell(int col, int row, uint32_t cp) {
	fbcon_cell_t key = fbcon_cell_key(cp, fbcon_fg, fbcon_bg);
	fbcon_cell_t* cell = fbcon_shadow_at(col, row);
	if (cell && cell->cp == key.cp && cell->fg == key.fg && cell->bg == key.bg) {
		return;
	}

	fbcon_font_putchar(col, row, cp, fbcon_fg, fbcon_bg);
	if (cell) {
		*cell = key;
	}

	fbcon_mark_cell(col, row);
}

static void fbcon_fill_cell(int col, int row) {
	fbcon_draw_cell(col, row, ' ');
}

static void fbcon_cursor_draw(void) {
	if (
		!fbcon_cursor_visible ||
		fbcon_cursor_drawn ||
		!kernel_fb.back ||
		!fbcon_cursor_underlay ||
		fbcon_cols <= 0 ||
		fbcon_rows <= 0
	) {
		return;
	}
	
	if (
		fbcon_cursor_col < 0 ||
		fbcon_cursor_col >= fbcon_cols ||
		fbcon_cursor_row < 0 ||
		fbcon_cursor_row >= fbcon_rows
	) {
		return;
	}

	int cw = cell_w_px();
	int ch = cell_h_px();
	if (cw <= 0 || ch <= 0 || (size_t)cw > fbcon_cursor_underlay_width || (size_t)ch > fbcon_cursor_underlay_height) {
		return;
	}

	int xo = xoff_px() + fbcon_cursor_col * cw;
	int yo = yoff_px() + fbcon_cursor_row * ch;
	if (xo < 0 || yo < 0 || xo + cw > (int)kernel_fb.width ||
	    yo + ch > (int)kernel_fb.height) {
		return;
	}

	fbcon_cell_t* cell = fbcon_shadow_at(fbcon_cursor_col, fbcon_cursor_row);
	uint32_t cp = ' ';
	uint32_t glyph = fbcon_bg;
	if (cell) {
		cp = cell->cp;
		glyph = cell->bg;
	}

	for (int y = 0; y < ch; y++) {
		uint32_t* line = (uint32_t*)(kernel_fb.back +
			(size_t)(yo + y) * kernel_fb.pitch + (size_t)xo * 4);
		for (int x = 0; x < cw; x++) {
			fbcon_cursor_underlay[(size_t)y * cw + x] = line[x];
		}
	}

	fbcon_font_putchar(fbcon_cursor_col, fbcon_cursor_row, cp, glyph, fbcon_fg);
	fbcon_mark_cell(fbcon_cursor_col, fbcon_cursor_row);
	fbcon_cursor_drawn = 1;
}

static void fbcon_cursor_erase(void) {
	if (!fbcon_cursor_drawn) {
		return;
	}
	
	int cw = cell_w_px();
	int ch = cell_h_px();
	int xo = xoff_px() + fbcon_cursor_col * cw;
	int yo = yoff_px() + fbcon_cursor_row * ch;

	// this if statement gen so big
	if (
		fbcon_cursor_underlay &&
		cw > 0 &&
		ch > 0 &&
		(size_t)cw <= fbcon_cursor_underlay_width &&
		(size_t)ch <= fbcon_cursor_underlay_height &&
		xo >= 0 &&
		yo >= 0 &&
		xo + cw <= (int)kernel_fb.width &&
		yo + ch <= (int)kernel_fb.height
	) {
		for (int y = 0; y < ch; y++) {
			uint32_t* line = (uint32_t*)(kernel_fb.back +
				(size_t)(yo + y) * kernel_fb.pitch + (size_t)xo * 4);
			
			for (int x = 0; x < cw; x++) {
				line[x] = fbcon_cursor_underlay[(size_t)y * cw + x];
			}
		}
		
		fbcon_mark_cell(fbcon_cursor_col, fbcon_cursor_row);
	}
	
	fbcon_cursor_drawn = 0;
}

static void fbcon_cursor_sync(void) {
	fbcon_cursor_erase();
	fbcon_cursor_col = fbcon_col;
	fbcon_cursor_row = fbcon_row;
	fbcon_cursor_draw();
}

static void fbcon_scroll(void) {
	int ch = cell_h_px();
	int cw = cell_w_px();
	int xo = xoff_px();
	int yo = yoff_px();
	int text_h = fbcon_rows * ch;
	int text_w = fbcon_cols * cw;

	if (!kernel_fb.back || ch <= 0 || cw <= 0 || text_h <= ch) {
		return;
	}

	for (int y = yo; y < yo + text_h - ch; y++) {
		uint8_t* dst = kernel_fb.back + (size_t)y * kernel_fb.pitch + (size_t)xo * 4;
		uint8_t* src = kernel_fb.back + (size_t)(y + ch) * kernel_fb.pitch + (size_t)xo * 4;
		fb_copy(dst, src, (size_t)text_w * 4);
	}

	for (int row = 0; row < ch; row++) {
		// gen unreadable ✌️✌️
		uint32_t* line = (uint32_t*)(kernel_fb.back +
			(size_t)(yo + text_h - ch + row) *
			kernel_fb.pitch +
			(size_t)xo * 4);
		
		uint32_t bg = 0xFF000000u | (fbcon_bg & 0x00FFFFFFu);
		for (int x = 0; x < text_w; x++) {
			line[x] = bg;
		}
	}

	if (fbcon_shadow) {
		memmove(
			fbcon_shadow,
			fbcon_shadow + fbcon_cols,
			(size_t)(fbcon_rows - 1) * (size_t)fbcon_cols * sizeof(fbcon_cell_t)
		);

		fbcon_shadow_blank_row(fbcon_rows - 1);
	}

	fbcon_mark_dirty(xo, yo, text_w, text_h);
	fbcon_row = fbcon_rows - 1;
}

static void fbcon_clear(void) {
	fbcon_cursor_drawn = 0;
	fbcon_row = 0;
	fbcon_col = 0;
	esc_state = ESC_IDLE;
	utf8_need = 0;
	fbcon_shadow_reset();
	if (!kernel_fb.back) {
		return;
	}
	
	uint32_t bg = 0xFF000000u | (fbcon_bg & 0x00FFFFFFu);
	for (uint32_t y = 0; y < kernel_fb.height; y++) {
		uint32_t* line = (uint32_t*)(kernel_fb.back + (size_t)y * kernel_fb.pitch);
		for (uint32_t x = 0; x < kernel_fb.width; x++) {
			line[x] = bg;
		}
	}
	
	fbcon_mark_dirty(0, 0, (int)kernel_fb.width, (int)kernel_fb.height);
	fbcon_cursor_sync();
}

void fbcon_initialize(void) {
	fbcon_cursor_erase();
	if (fbcon_cursor_underlay) {
		kfree(fbcon_cursor_underlay);
		fbcon_cursor_underlay = NULL;
		fbcon_cursor_underlay_width = 0;
		fbcon_cursor_underlay_height = 0;
	}

	if (fbcon_shadow) {
		kfree(fbcon_shadow);
		fbcon_shadow = NULL;
	}

	fbcon_default_fg = 0xAAAAAA;
	fbcon_default_bg = 0x000000;
	fbcon_fg = fbcon_default_fg;
	fbcon_bg = fbcon_default_bg;
	fbcon_scroll_wrap = 1;
	fbcon_cursor_visible = 1;
	fbcon_cursor_drawn = 0;
	esc_state = ESC_IDLE;
	utf8_need = 0;

	if (fbcon_font_init() != 0) {
		fbcon_cols = 0;
		fbcon_rows = 0;
		return;
	}

	fbcon_size_t s = fbcon_font_getsize();
	fbcon_cols = s.cols;
	fbcon_rows = s.rows;

	size_t cells = (size_t)fbcon_cols * (size_t)fbcon_rows;
	if (cells > 0 && cells <= UINT32_MAX / sizeof(fbcon_cell_t)) {
		fbcon_shadow = kmalloc((uint32_t)(cells * sizeof(fbcon_cell_t)), 4u);
	}

	int cw = cell_w_px();
	int ch = cell_h_px();
	if (cw > 0 && ch > 0 && (uint64_t)cw * (uint64_t)ch * sizeof(uint32_t) <= UINT32_MAX) {
		fbcon_cursor_underlay = kmalloc((uint32_t)((size_t)cw * (size_t)ch * sizeof(uint32_t)), 4u);
		if (fbcon_cursor_underlay) {
			fbcon_cursor_underlay_width = (size_t)cw;
			fbcon_cursor_underlay_height = (size_t)ch;
		}
	}
	
	fbcon_clear();
	fbcon_cursor_sync();
	fbcon_flip();
}

static void fbcon_advance_row(void) {
	if (++fbcon_row >= fbcon_rows) {
		if (fbcon_scroll_wrap) {
			fbcon_scroll();
		} else {
			fbcon_row = fbcon_rows - 1;
		}
	}
}

static void fbcon_wrap_or_stick(void) {
	if (fbcon_scroll_wrap) {
		fbcon_col = 0;
		fbcon_advance_row();
	} else {
		if (fbcon_cols > 0) {
			fbcon_col = fbcon_cols - 1;
		}
	}
}

static void csi_reset(void) {
	for (uint8_t i = 0; i < CSI_MAX_PARAMS; i++) {
		csi_params[i] = 0;
	}
	
	csi_param_count = 0;
	csi_current = 0;
	csi_has_current = 0;
	csi_private = 0;
}

static void csi_push_param(void) {
	if (csi_param_count < CSI_MAX_PARAMS) {
		csi_params[csi_param_count++] = csi_has_current ? csi_current : -1;
	}
	
	csi_current = 0;
	csi_has_current = 0;
}

static int csi_param(int idx, int def) {
	if (idx >= csi_param_count || csi_params[idx] < 0) {
		return def;
	}
	
	return csi_params[idx];
}

static uint32_t ansi_basic_rgb(int n) {
	switch (n) {
		case 0:
			return 0x000000;
		case 1:
			return 0xAA0000;
		case 2:
			return 0x00AA00;
		case 3:
			return 0xAA5500;
		case 4:
			return 0x0000AA;
		case 5:
			return 0xAA00AA;
		case 6:
			return 0x00AAAA;
		case 7:
			return 0xAAAAAA;
		default:
			return 0xAAAAAA;
	}
}

static uint32_t ansi_bright_rgb(int n) {
	switch (n) {
		case 0:
			return 0x555555;
		case 1:
			return 0xFF5555;
		case 2:
			return 0x55FF55;
		case 3:
			return 0xFFFF55;
		case 4:
			return 0x5555FF;
		case 5:
			return 0xFF55FF;
		case 6:
			return 0x55FFFF;
		case 7:
			return 0xFFFFFF;
		default:
			return 0xFFFFFF;
	}
}

static void fbcon_apply_sgr(void) {
	if (csi_param_count == 0) {
		fbcon_fg = fbcon_default_fg;
		fbcon_bg = fbcon_default_bg;
		return;
	}

	uint32_t fg = fbcon_fg;
	uint32_t bg = fbcon_bg;

	for (uint8_t i = 0; i < csi_param_count; i++) {
		int p = csi_params[i] < 0 ? 0 : csi_params[i];
		if (p == 0) {
			fg = fbcon_default_fg;
			bg = fbcon_default_bg;
		} else if (p == 7 || p == 27) {
			uint32_t t = fg;
			fg = bg;
			bg = t;
		} else if (p == 22) {
		} else if (p >= 30 && p <= 37) {
			fg = ansi_basic_rgb(p - 30);
		} else if (p == 39) {
			fg = fbcon_default_fg;
		} else if (p >= 40 && p <= 47) {
			bg = ansi_basic_rgb(p - 40);
		} else if (p == 49) {
			bg = fbcon_default_bg;
		} else if (p >= 90 && p <= 97) {
			fg = ansi_bright_rgb(p - 90);
		} else if (p >= 100 && p <= 107) {
			bg = ansi_bright_rgb(p - 100);
		}
	}

	fbcon_fg = fg;
	fbcon_bg = bg;
}

static void fbcon_clear_line_from_cursor(void) {
	for (int x = fbcon_col; x < fbcon_cols; x++) {
		fbcon_fill_cell(x, fbcon_row);
	}
}

static void fbcon_clear_line_to_cursor(void) {
	for (int x = 0; x <= fbcon_col && x < fbcon_cols; x++) {
		fbcon_fill_cell(x, fbcon_row);
	}
}

static void fbcon_clear_line(void) {
	for (int x = 0; x < fbcon_cols; x++) {
		fbcon_fill_cell(x, fbcon_row);
	}
}

static void fbcon_clear_screen_from_cursor(void) {
	fbcon_clear_line_from_cursor();
	for (int y = fbcon_row + 1; y < fbcon_rows; y++) {
		for (int x = 0; x < fbcon_cols; x++) {
			fbcon_fill_cell(x, y);
		}
	}
}

static void fbcon_clear_screen_to_cursor(void) {
	for (int y = 0; y < fbcon_row && y < fbcon_rows; y++) {
		for (int x = 0; x < fbcon_cols; x++) {
			fbcon_fill_cell(x, y);
		}
	}
	
	fbcon_clear_line_to_cursor();
}

static void fbcon_csi_dispatch(char final) {
	int p1 = csi_param(0, -1);
	int p2 = csi_param(1, -1);

	fbcon_cursor_erase();
	switch (final) {
	case 'A': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_row -= n;
		if (fbcon_row < 0) {
			fbcon_row = 0;
		}
		
		break;
	}
	case 'B': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_row += n;
		if (fbcon_row >= fbcon_rows) {
			fbcon_row = fbcon_rows - 1;
		}
		
		break;
	}
	case 'C': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_col += n;
		if (fbcon_col >= fbcon_cols) {
			fbcon_col = fbcon_cols - 1;
		}
		
		break;
	}
	case 'D': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_col -= n;
		if (fbcon_col < 0) {
			fbcon_col = 0;
		}
		
		break;
	}
	case 'E': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_col = 0;
		fbcon_row += n;
		if (fbcon_row >= fbcon_rows) {
			fbcon_row = fbcon_rows - 1;
		}
		
		break;
	}
	case 'F': {
		int n = csi_param(0, 1);
		if (n < 1) {
			n = 1;
		}
		
		fbcon_col = 0;
		fbcon_row -= n;
		if (fbcon_row < 0) {
			fbcon_row = 0;
		}
		
		break;
	}
	case 'G': {
		int col = csi_param(0, 1);
		if (col < 1) {
			col = 1;
		}
		
		fbcon_col = col - 1;
		if (fbcon_col >= fbcon_cols) {
			fbcon_col = fbcon_cols - 1;
		}
		
		break;
	}
	case 'H':
	case 'f': {
		int row = csi_param(0, 1);
		int col = csi_param(1, 1);
		if (row < 1) {
			row = 1;
		}
		
		if (col < 1) {
			col = 1;
		}
		
		fbcon_row = row - 1;
		fbcon_col = col - 1;
		if (fbcon_row >= fbcon_rows) {
			fbcon_row = fbcon_rows - 1;
		}
		
		if (fbcon_col >= fbcon_cols) {
			fbcon_col = fbcon_cols - 1;
		}
		
		break;
	}
	case 'J': {
		int mode = csi_param(0, 0);
		if (mode == 2) {
			fbcon_clear();
		} else if (mode == 0) {
			fbcon_clear_screen_from_cursor();
		} else if (mode == 1) {
			fbcon_clear_screen_to_cursor();
		}
		
		break;
	}
	case 'K': {
		int mode = csi_param(0, 0);
		if (mode == 0) {
			fbcon_clear_line_from_cursor();
		} else if  (mode == 1) {
			fbcon_clear_line_to_cursor();
		} else if (mode == 2) {
			fbcon_clear_line();
		}
		break;
	}
	case 'm':
		fbcon_apply_sgr();
		break;
	case 's':
		(void)p1;
		(void)p2;
		break;
	case 'u':
		break;
	case 'h':
		if (csi_private && csi_param(0, 0) == 25) {
			fbcon_cursor_visible = 1;
		} else if (csi_private && csi_param(0, 0) == 7) {
			fbcon_scroll_wrap = 1;
		}
		
		break;
	case 'l':
		if (csi_private && csi_param(0, 0) == 25) {
			fbcon_cursor_visible = 0;
		} else if (csi_private && csi_param(0, 0) == 7) {
			fbcon_scroll_wrap = 0;
		}
		
		break;
	default:
		break;
	}
	
	fbcon_cursor_sync();
}

static const uint8_t vga_to_ansi[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

static uint32_t fbcon_vga_color(int c) {
	c &= 15;
	if (c >= 8) {
		return ansi_bright_rgb(vga_to_ansi[c - 8]);
	}

	return ansi_basic_rgb(vga_to_ansi[c]);
}

static void fbcon_escape(uint8_t byte) {
	if (esc_state == ESC_PREFIX) {
		if (byte == '[') {
			esc_state = ESC_CSI;
			csi_reset();
			return;
		}
		
		if (byte == 'c') {
			fbcon_initialize();
			esc_state = ESC_IDLE;
			return;
		}
		
		esc_state = ESC_IDLE;
		return;
	}

	if (esc_state == ESC_CSI) {
		if (byte >= '0' && byte <= '9') {
			csi_current = csi_current * 10 + (byte - '0');
			if (csi_current > 9999) csi_current = 9999;
			csi_has_current = 1;
			return;
		}
		
		if (byte == ';') {
			csi_push_param();
			return;
		}
		
		if (byte == '?') {
			if (csi_param_count == 0 && !csi_has_current) {
				csi_private = 1;
			}
			
			return;
		}
		
		if (byte >= 0x20 && byte <= 0x2F) {
			return;
		}
		
		if (byte >= 0x40 && byte <= 0x7E) {
			csi_push_param();
			fbcon_csi_dispatch((char)byte);
			esc_state = ESC_IDLE;
			return;
		}
		
		esc_state = ESC_IDLE;
		return;
	}
}

static int utf8_feed(uint8_t b, uint32_t* cp) {
	if (utf8_need) {
		if ((b & 0xC0) != 0x80) {
			utf8_need = 0;
			return -1;
		}

		utf8_cp = (utf8_cp << 6) | (b & 0x3Fu);
		if (--utf8_need) {
			return 0;
		}

		if (utf8_cp < utf8_min || utf8_cp > 0x10FFFFu || (utf8_cp >= 0xD800u && utf8_cp <= 0xDFFFu)) {
			*cp = UTF8_REPLACEMENT;
		} else {
			*cp = utf8_cp;
		}

		return 1;
	}

	if (b < 0x80) {
		*cp = b;
		return 1;
	}

	if (b >= 0xC2 && b <= 0xDF) {
		utf8_cp = b & 0x1Fu;
		utf8_min = 0x80;
		utf8_need = 1;
		return 0;
	}

	if (b >= 0xE0 && b <= 0xEF) {
		utf8_cp = b & 0x0Fu;
		utf8_min = 0x800;
		utf8_need = 2;
		return 0;
	}

	if (b >= 0xF0 && b <= 0xF4) {
		utf8_cp = b & 0x07u;
		utf8_min = 0x10000;
		utf8_need = 3;
		return 0;
	}

	*cp = UTF8_REPLACEMENT;
	return 1;
}

static void fbcon_put_cp(uint32_t cp) {
	fbcon_cursor_erase();

	if (cp == '\n') {
		fbcon_col = 0;
		fbcon_advance_row();
	} else if (cp == '\f') {
		fbcon_clear();
		fbcon_commit();
		return;
	} else if (cp == '\r') {
		fbcon_col = 0;
	} else if (cp == '\t') {
		int spaces = 4 - (fbcon_col % 4);
		for (int i = 0; i < spaces; i++) {
			fbcon_fill_cell(fbcon_col, fbcon_row);
			fbcon_col++;
			if (fbcon_col >= fbcon_cols) {
				fbcon_wrap_or_stick();
			}
		}
	} else if (cp == '\b') {
		if (fbcon_col > 0) {
			fbcon_col--;
		} else if (fbcon_row > 0) {
			fbcon_row--;
			fbcon_col = fbcon_cols - 1;
		}
	} else if (cp == '\a') {
		beepr_beep();
	} else if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) {
	} else {
		fbcon_draw_cell(fbcon_col, fbcon_row, cp);
		fbcon_col++;
		if (fbcon_col >= fbcon_cols) {
			fbcon_wrap_or_stick();
		}
	}

	fbcon_cursor_sync();
	fbcon_commit();
}

void fbcon_putchar(char c) {
	unsigned char uc = (unsigned char)c;

	if (fbcon_cols <= 0 || fbcon_rows <= 0) {
		return;
	}

	if (fb_dvc_held()) {
		return;
	}

	if (esc_state != ESC_IDLE) {
		if (uc < 0x80) {
			fbcon_escape(uc);
			if (esc_state == ESC_IDLE) {
				fbcon_commit();
			}

			return;
		}

		esc_state = ESC_IDLE;
	}

	uint32_t cp = 0;
	int r = utf8_feed(uc, &cp);
	if (r < 0) {
		fbcon_put_cp(UTF8_REPLACEMENT);
		r = utf8_feed(uc, &cp);
	}

	if (r <= 0) {
		return;
	}

	if (cp == ESC_BYTE) {
		esc_state = ESC_PREFIX;
		return;
	}

	fbcon_put_cp(cp);
}

void fbcon_write(const char* data, size_t size) {
	fbcon_batching = 1;
	for (size_t i = 0; i < size; i++) {
		fbcon_putchar(data[i]);
	}

	fbcon_batching = 0;
	fbcon_flip();
}

void fbcon_writestring(const char* data) {
	fbcon_write(data, strlen(data));
}

void fbcon_fsetcolor(enum ansi_color fg_color, enum ansi_color bg_color) {
	fbcon_fg = fbcon_vga_color((int)fg_color);
	fbcon_bg = fbcon_vga_color((int)bg_color);
}

void fbcon_flip(void) {
	if (fb_dvc_held()) {
		return;
	}

	if (dirty_x1 > dirty_x0 && dirty_y1 > dirty_y0) {
		fb_flip_rect((uint32_t)dirty_x0, (uint32_t)dirty_y0, (uint32_t)dirty_x1, (uint32_t)dirty_y1);
	}

	dirty_x0 = 0;
	dirty_x1 = 0;
	dirty_y0 = 0;
	dirty_y1 = 0;
}

void fbcon_release(void) {
	if (fbcon_cols <= 0 || fbcon_rows <= 0) {
		return;
	}

	fbcon_clear();
	fb_flip();
	
	dirty_x0 = 0;
	dirty_x1 = 0;
	dirty_y0 = 0;
	dirty_y1 = 0;
}

int fbcon_get_rows(void) {
	return fbcon_rows;
}

int fbcon_get_cols(void) {
	return fbcon_cols;
}