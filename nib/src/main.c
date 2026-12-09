/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "editor.h"
#include <panuti/handle.h>
#include <panuti/stream.h>

#define LINE_LEN_MAX (INT_MAX - 8)

#define ANSI_CLEAR "\033[0m\033[2J\033[H"
#define ANSI_HIDE_CURSOR "\033[?25l"
#define ANSI_SHOW_CURSOR "\033[?25h"
#define ANSI_NO_WRAP "\033[?7l"
#define ANSI_RESTORE "\033[0m\033[?7h\033[?25h"
#define ANSI_STATUS "\033[0;30;47m"
#define ANSI_ERROR "\033[0;97;41m"
#define ANSI_DEFAULT "\033[0;37m"

// why is this called egg?
// i was gonna call it eg for editor global.
// but then the brilliant joke of EGG arrived.
// the name is very annoying to work with.
// but its for the sake of it
editor_global_t EGG;

static int screen_rows = ROWS;
static int screen_cols = COLS;

char arrow_motion_key(keycode_t keycode) {
	switch (keycode) {
		case KEYCODE_UP:
			return 'k';
		case KEYCODE_DOWN:
			return 'j';
		case KEYCODE_LEFT:
			return 'h';
		case KEYCODE_RIGHT:
			return 'l';
		default:
			return 0;
	}
}

bool move_cursor_by_arrow(keycode_t keycode, int count) {
	char c = arrow_motion_key(keycode);
	if (c == 0) {
		return false;
	}

	if (count < 1) {
		count = 1;
	}

	int y = EGG.cur_y;
	int x = EGG.cur_x;
	bool moved = false;

	for (int i = 0; i < count; i++) {
		bool stepped = false;

		switch (c) {
			case 'h':
				if (x > 0) {
					x--;
					stepped = true;
				}
				
				break;
			case 'l':
				if (x < EGG.lines[y].len) {
					x++;
					stepped = true;
				}
				
				break;
			case 'j':
				if (y + 1 < EGG.nlines) {
					y++;
					if (x > EGG.lines[y].len) {
						x = EGG.lines[y].len;
					}
					
					stepped = true;
				}
				
				break;
			case 'k':
				if (y > 0) {
					y--;
					if (x > EGG.lines[y].len) {
						x = EGG.lines[y].len;
					}
					
					stepped = true;
				}
				
				break;
			default:
				break;
		}

		if (!stepped) {
			break;
		}

		moved = true;
	}

	if (moved) {
		EGG.cur_y = y;
		EGG.cur_x = x;
	}

	return moved;
}

static void line_init(line_t* l) {
	l->string = NULL;
	l->len = 0;
	l->cap = 0;
}

bool line_reserve(line_t* l, int cap) {
	if (cap < 0) {
		return false;
	}

	if (l->cap >= cap) {
		return true;
	}

	int ncap = l->cap ? l->cap : 16;
	while (ncap < cap) {
		if (ncap > INT_MAX / 2) {
			ncap = cap;
			break;
		}

		ncap *= 2;
	}

	char* ns = realloc(l->string, (size_t)ncap);
	if (!ns) {
		return false;
	}

	l->string = ns;
	l->cap = ncap;
	return true;
}

bool line_set(line_t* l, const char* str, int len) {
	if (len < 0 || len > LINE_LEN_MAX) {
		return false;
	}

	if (!line_reserve(l, len + 1)) {
		return false;
	}

	memcpy(l->string, str, len);
	l->string[len] = '\0';
	l->len = len;
	return true;
}

bool line_append(line_t* l, char c) {
	if (l->len >= LINE_LEN_MAX) {
		return false;
	}

	if (!line_reserve(l, l->len + 2)) {
		return false;
	}

	l->string[l->len++] = c;
	l->string[l->len] = '\0';
	return true;
}

bool line_insert(line_t* l, int pos, char c) {
	if (pos < 0) {
		pos = 0;
	}
	if (pos > l->len) {
		pos = l->len;
	}

	if (l->len >= LINE_LEN_MAX) {
		return false;
	}

	if (!line_reserve(l, l->len + 2)) {
		return false;
	}

	memmove(l->string + pos + 1, l->string + pos, l->len - pos);
	l->string[pos] = c;
	l->len++;
	l->string[l->len] = '\0';
	return true;
}

bool line_backspace_at(line_t* l, int pos) {
	if (pos < 0 || pos >= l->len) {
		return false;
	}

	memmove(l->string + pos, l->string + pos + 1, (size_t)(l->len - pos - 1));
	l->len--;
	l->string[l->len] = '\0';
	return true;
}

void line_backspace(line_t* l) {
	line_backspace_at(l, l->len - 1);
}

void line_free(line_t* l) {
	free(l->string);
	line_init(l);
}

void editor_free(void) {
	for (int i = 0; i < EGG.nlines; i++) {
		line_free(&EGG.lines[i]);
	}

	free(EGG.lines);
	EGG.lines = NULL;
	EGG.nlines = 0;
	EGG.capl = 0;

	line_free(&EGG.errormsg);
	line_free(&EGG.cmstate.command);
}

line_t* line_new_at(int at) {
	if (EGG.nlines == EGG.capl) {
		int ncap;

		if (EGG.capl == 0) {
			ncap = 64;
		} else if (EGG.capl > INT_MAX / 2) {
			if (EGG.capl == INT_MAX) {
				return NULL;
			}

			ncap = INT_MAX;
		} else {
			ncap = EGG.capl * 2;
		}

		if (ncap > INT_MAX / (int)sizeof(line_t)) {
			return NULL;
		}

		line_t* nl = realloc(EGG.lines, (size_t)ncap * sizeof(line_t));
		if (!nl) {
			return NULL;
		}

		EGG.lines = nl;
		EGG.capl = ncap;
	}

	if (at < 0) {
		at = 0;
	}
	if (at > EGG.nlines) {
		at = EGG.nlines;
	}

	memmove(&EGG.lines[at + 1], &EGG.lines[at], (size_t)(EGG.nlines - at) * sizeof(line_t));

	line_init(&EGG.lines[at]);
	EGG.nlines++;

	return &EGG.lines[at];
}

bool line_delete_at(int at) {
	if (at < 0 || at >= EGG.nlines) {
		return false;
	}

	line_free(&EGG.lines[at]);

	memmove(&EGG.lines[at], &EGG.lines[at + 1], (size_t)(EGG.nlines - at - 1) * sizeof(line_t));

	EGG.nlines--;
	return true;
}

bool add_line(const char* str, int len) {
	line_t* l = line_new_at(EGG.nlines);
	if (!l) {
		return false;
	}

	if (!line_set(l, str, len)) {
		line_delete_at(EGG.nlines - 1);
		return false;
	}

	return true;
}

void set_errmsg(const char* msg) {
	line_set(&EGG.errormsg, msg, (int)strlen(msg));
	EGG.show_errmsg = true;
}

static char* tmp_path(const char* path) {
	size_t len = strlen(path);
	char* tmp = malloc(len + 6);
	if (!tmp) {
		return NULL;
	}

	memcpy(tmp, path, len);
	memcpy(tmp + len, ".ntmp", 6);
	return tmp;
}

load_status_t load(const char* path) {
	char* stale = tmp_path(path);
	if (stale) {
		if (nexist(stale)) {
			panutisysf_unlink(stale);
		}

		free(stale);
	}

	dirent_entry_t dr;
	int32_t sr = stat(path, &dr);

	if (sr != 0) {
		if (sr != (int32_t)PANUTIERRNO_NOTFOUND) {
			return LOAD_EIO;
		}

		EGG.trailing_nl = true;

		if (!add_line("", 0)) {
			return LOAD_EOOM;
		}

		return LOAD_NEW;
	}

	if (dr.type == INODE_DIR) {
		return LOAD_ENOTDIR;
	}

	size_t size = dr.size;
	if (size == (size_t)-1) {
		return LOAD_EOOM;
	}

	char* data = malloc(size + 1);
	if (!data) {
		return LOAD_EOOM;
	}

	int fd = handle_open(path);
	if (fd < 0) {
		free(data);
		return LOAD_EIO;
	}

	size_t b = 0;
	while (b < size) {
		int n = handle_read(fd, data + b, size - b);
		if (n < 0) {
			handle_close(fd);
			free(data);
			return LOAD_EIO;
		}

		if (n == 0) {
			break;
		}

		b += (size_t)n;
	}

	handle_close(fd);

	if (b < size) {
		free(data);
		return LOAD_EIO;
	}

	size_t start = 0;
	for (size_t i = 0; i < b; i++) {
		if (data[i] == '\n') {
			if (i - start > (size_t)LINE_LEN_MAX) {
				free(data);
				return LOAD_EOOM;
			}

			if (!add_line(data + start, (int)(i - start))) {
				free(data);
				return LOAD_EOOM;
			}

			start = i + 1;
		}
	}

	if (start < b) {
		if (b - start > (size_t)LINE_LEN_MAX) {
			free(data);
			return LOAD_EOOM;
		}

		if (!add_line(data + start, (int)(b - start))) {
			free(data);
			return LOAD_EOOM;
		}
	}

	if (EGG.nlines == 0) {
		if (!add_line("", 0)) {
			free(data);
			return LOAD_EOOM;
		}
	}

	EGG.trailing_nl = (b > 0 && data[b - 1] == '\n');

	free(data);
	return LOAD_OK;
}

static bool write_all(int fd, const void* data, size_t len) {
	const char* p = data;
	size_t off = 0;

	while (off < len) {
		int w = handle_write(fd, p + off, len - off);
		if (w <= 0) {
			return false;
		}

		off += (size_t)w;
	}

	return true;
}

bool save(const char* path) {
	if (!EGG.dirty && nexist(path)) {
		return true;
	}

	char* tmp = tmp_path(path);
	if (!tmp) {
		return false;
	}

	if (!nexist(tmp)) {
		if (panutisysf_mkfile(tmp) < 0) {
			free(tmp);
			return false;
		}
	}

	int fd = handle_open(tmp);
	if (fd < 0) {
		free(tmp);
		return false;
	}

	uint64_t zero = 0;

	if (panutisysf_resize(fd, &zero) < 0) {
		handle_close(fd);
		panutisysf_unlink(tmp);
		free(tmp);
		return false;
	}

	bool ok = true;

	for (int i = 0; i < EGG.nlines && ok; i++) {
		if (EGG.lines[i].len > 0) {
			ok = write_all(fd, EGG.lines[i].string, (size_t)EGG.lines[i].len);
		}

		if (ok && (i + 1 < EGG.nlines || EGG.trailing_nl)) {
			char nl = '\n';
			ok = write_all(fd, &nl, 1);
		}
	}

	handle_close(fd);

	if (ok) {
		ok = panutisysf_rename(tmp, path) == 0;
	}

	if (!ok) {
		panutisysf_unlink(tmp);
	}

	free(tmp);

	if (ok) {
		EGG.dirty = false;
	}

	return ok;
}

void goto_line(int y) {
	EGG.cur_y = y;
	EGG.cur_x = 0;

	while (EGG.cur_x < EGG.lines[y].len &&
		(EGG.lines[y].string[EGG.cur_x] == ' ' || EGG.lines[y].string[EGG.cur_x] == '\t')) {
		EGG.cur_x++;
	}
}

static int line_width(const line_t* l, int start, int x) {
	int col = 0;

	for (int i = start; i < x && i < l->len; i++) {
		if (l->string[i] == '\t') {
			col = (col / 8 + 1) * 8;
		} else {
			col++;
		}
	}

	return col;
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

	int fd = handle_open(path);
	if (fd < 0) {
		return;
	}

	char buf[16];
	int n = handle_read(fd, buf, sizeof(buf) - 1);
	handle_close(fd);

	if (n <= 0) {
		return;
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
			return;
		}
	}

	if (!seen || value <= 0) {
		return;
	}

	*out = value;
}

// draw's job is to draw to the screen
// all it must do is take in the current ui state
// it shouldnt write anything, just display
void draw(void) {
	char buf[(screen_rows + 1) * (16 + screen_cols) + 128];
	size_t n = 0;

	n = ansi_append(buf, n, ANSI_HIDE_CURSOR);

	for (int r = 0; r < screen_rows; r++) {
		n = ansi_cursor(buf, n, r, 0);

		int row = EGG.vup_y + r;
		int col = 0;

		if (row < EGG.nlines) {
			line_t* l = &EGG.lines[row];

			for (int i = EGG.vup_x; i < l->len && col < screen_cols; i++) {
				unsigned char c = (unsigned char)l->string[i];

				if (c == '\t') {
					int next = (col / 8 + 1) * 8;
					while (col < next && col < screen_cols) {
						buf[n + col++] = ' ';
					}
				} else {
					buf[n + col++] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
				}
			}
		}

		memset(buf + n + col, ' ', screen_cols - col);
		n += screen_cols;
	}

	n = ansi_cursor(buf, n, screen_rows, 0);
	n = ansi_append(buf, n, ANSI_STATUS);

	const char* mode_str;
	switch (EGG.mode) {
		case EM_COMMAND:
			mode_str = "COMMAND";
			break;
		case EM_INSERT:
			mode_str = "INSERT";
			break;
		default:
			mode_str = "NORMAL";
			break;
	}

	int mode_len = (int)strlen(mode_str);
	int mode_col = screen_cols - mode_len;

	if (mode_col < 0) {
		mode_col = 0;
	}

	int lim = mode_col - 1;
	if (lim < 0) {
		lim = 0;
	}

	bool err = EGG.mode != EM_COMMAND && EGG.show_errmsg;

	if (err) {
		n = ansi_append(buf, n, ANSI_ERROR);
	}

	int slen = 0;
	if (EGG.mode == EM_COMMAND) {
		buf[n++] = ':';
		slen++;

		for (int i = 0; i < EGG.cmstate.command.len && slen < lim; i++) {
			unsigned char c = (unsigned char)EGG.cmstate.command.string[i];
			buf[n++] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
			slen++;
		}
	} else if (EGG.mode == EM_NORMAL &&
		(EGG.nmstate.count > 0 || EGG.nmstate.operator_count > 0)) {
		char digits[16];
		int ndigits = 0;
		int value = EGG.nmstate.count > 0 ? EGG.nmstate.count : EGG.nmstate.operator_count;

		while (value > 0 && ndigits < 16) {
			digits[ndigits++] = (char)('0' + value % 10);
			value /= 10;
		}

		while (ndigits > 0 && slen < lim) {
			buf[n++] = digits[--ndigits];
			slen++;
		}
	} else if (EGG.show_errmsg) {
		for (int i = 0; i < EGG.errormsg.len && slen < lim; i++) {
			unsigned char c = (unsigned char)EGG.errormsg.string[i];
			buf[n++] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
			slen++;
		}
	} else {
		const char* name = EGG.path ? EGG.path : "[no name]";

		if (EGG.path) {
			for (const char* p = EGG.path; *p != '\0'; p++) {
				if (*p == '/') {
					name = p + 1;
				}
			}
		}

		for (const char* p = name; *p != '\0' && slen < lim; p++) {
			unsigned char c = (unsigned char)*p;
			buf[n++] = (c < 0x20 || c == 0x7F) ? '?' : (char)c;
			slen++;
		}

		if (EGG.dirty && slen < lim) {
			buf[n++] = '*';
			slen++;
		}
	}

	if (err) {
		n = ansi_append(buf, n, ANSI_STATUS);
	}

	memset(buf + n, ' ', screen_cols - slen);
	n += screen_cols - slen;

	n = ansi_cursor(buf, n, screen_rows, mode_col);

	for (const char* p = mode_str; *p != '\0'; p++) {
		buf[n++] = *p;
	}

	n = ansi_append(buf, n, ANSI_DEFAULT);

	int ccx;
	int ccy = EGG.cur_y - EGG.vup_y;

	if (EGG.mode == EM_COMMAND) {
		ccx = 1 + EGG.cmstate.command.len;
		ccy = screen_rows;
	} else {
		ccx = line_width(&EGG.lines[EGG.cur_y], EGG.vup_x, EGG.cur_x);
	}

	if (ccx >= screen_cols) {
		ccx = screen_cols - 1;
	}

	n = ansi_cursor(buf, n, ccy, ccx);
	n = ansi_append(buf, n, ANSI_SHOW_CURSOR);

	stream_write(0, buf, n);
}

int main(int argc, char** argv) {
	if (argc >= 2 && strcmp(argv[1], "-h") == 0) {
		printf("nib 0.2\n");
		printf("usage: nib [file]\n");

		return 0;
	}

	EGG.path = nullptr;
	EGG.path_owned = false;

	if (argc >= 2) {
		EGG.path = strdup(argv[1]);
		if (!EGG.path) {
			printf("nib: out of memory\n");
			return -1;
		}
		
		EGG.path_owned = true;

		switch (load(EGG.path)) {
			case LOAD_OK:
			case LOAD_NEW:
				break;
			case LOAD_EOOM:
				printf("nib: out of memory loading \"%s\"\n", argv[1]);
				free(EGG.path);
				editor_free();
				return -1;
			case LOAD_ENOTDIR:
				printf("nib: \"%s\" is a directory\n", argv[1]);
				free(EGG.path);
				editor_free();
				return -1;
			case LOAD_EIO:
			default:
				printf("nib: could not read \"%s\"\n", argv[1]);
				free(EGG.path);
				editor_free();
				return -1;
		}
	} else {
		if (!add_line("", 0)) {
			printf("nib: out of memory\n");
			editor_free();
			return -1;
		}
		
		EGG.dirty = false;
	}

	char tty_path[128];
	int mode_fd = -1;
	bool mode_switched = false;
	
	if (spath(0, 0, tty_path, sizeof(tty_path)) == 0 && tty_path[0] != '\0') {
		size_t tlen = strlen(tty_path);
		const char* suf = "/tty";
		size_t slen = 4;
		
		if (tlen >= slen && strcmp(tty_path + tlen - slen, suf) == 0) {
			char base[128];
			size_t blen = tlen - slen;

			if (blen >= sizeof(base)) {
				blen = sizeof(base) - 1;
			}

			memcpy(base, tty_path, blen);
			base[blen] = '\0';

			int rows = 0;
			int cols = 0;
			read_tty_dim(base, "rows", &rows);
			read_tty_dim(base, "cols", &cols);

			if (rows > 1) {
				screen_rows = rows - 1;
			}

			if (cols > 0) {
				screen_cols = cols;
			}

			char mode_path[144];

			if (blen + sizeof("/mode") <= sizeof(mode_path)) {
				memcpy(mode_path, base, blen);
				memcpy(mode_path + blen, "/mode", sizeof("/mode"));
				mode_fd = handle_open(mode_path);
			}
			
			if (mode_fd >= 0) {
				if (handle_write(mode_fd, "raw", 3) == 3) {
					mode_switched = true;
				}
			}
		}
	}

	if (!mode_switched) {
		if (mode_fd >= 0) {
			handle_close(mode_fd);
		}
		
		printf("nib: tty input is not available\n");
		editor_free();
		return -1;
	}

	printf(ANSI_CLEAR);
	stream_write(0, ANSI_NO_WRAP, sizeof(ANSI_NO_WRAP) - 1);

	// main loop
	while (1) {
		draw();
		
		keypacket_t kp;
		int n = stream_read(0, &kp, sizeof(kp));

		if (n < 0) {
			set_errmsg("keyboard read error");
			panutisysf_yield();
			continue;
		}

		if (n != (int)(sizeof(kp))) {
			continue;
		}

		if (!kp.pressed) {
			continue;
		}

		// mode handling values
		// 0 = continue
		// 1 = quit
		// 2 = error
		int hc = 0;
		
		switch (EGG.mode) {
			case EM_NORMAL:
				hc = handin_normal(kp);
				break;
			case EM_COMMAND:
				hc = handin_command(kp);
				break;
			case EM_INSERT:
				hc = handin_insert(kp);
				break;
			default:
				hc = 1;
				break;
		}

		if (hc == 1) {
			break;
		} else if (hc == 2) {
			EGG.show_errmsg = true;
		}
		
		if (EGG.cur_x > EGG.lines[EGG.cur_y].len) {
			EGG.cur_x = EGG.lines[EGG.cur_y].len;
		}

		if (EGG.cur_y < EGG.vup_y) {
			EGG.vup_y = EGG.cur_y;
		}

		if (EGG.cur_y >= EGG.vup_y + screen_rows) {
			EGG.vup_y = EGG.cur_y - screen_rows + 1;
		}

		if (EGG.cur_x < EGG.vup_x) {
			EGG.vup_x = EGG.cur_x;
		}

		if (EGG.cur_x >= EGG.vup_x + screen_cols) {
			EGG.vup_x = EGG.cur_x - screen_cols + 1;
		}
	}

	stream_write(0, ANSI_RESTORE, sizeof(ANSI_RESTORE) - 1);
	printf(ANSI_CLEAR);
	
	if (mode_fd >= 0) {
		if (mode_switched) {
			handle_write(mode_fd, "cooked", 6);
		}
		
		handle_close(mode_fd);
	}
	
	if (EGG.path_owned && EGG.path) {
		free(EGG.path);
		EGG.path = nullptr;
	}
	
	editor_free();
	
	return 0;
}