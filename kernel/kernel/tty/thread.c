/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <kernel/tty.h>
#include <kernel/irq.h>
#include <kernel/sched/sched.h>
#include <kernel/sched/task.h>
#include <kernel/sched/wait.h>
#include <string.h>
#include "tty_internal.h"

static tty_t* tty_thread_boot_arg;

static void tty_ring_push(tty_t* tty, const keypacket_t* pkt) {
	if (tty->rcount == TTY_RING) {
		return;
	}
	
	tty->ring[tty->rtail] = *pkt;
	tty->rtail = (tty->rtail + 1) % TTY_RING;
	tty->rcount++;
}

static void tty_ascii_ring_push(tty_t* tty, uint8_t byte) {
	if (tty->ascii_count == sizeof(tty->ascii_ring)) {
		return;
	}
	
	tty->ascii_ring[tty->ascii_tail] = byte;
	tty->ascii_tail = (tty->ascii_tail + 1) % sizeof(tty->ascii_ring);
	tty->ascii_count++;
}

static void tty_emit_ascii_byte(tty_t* tty, uint8_t byte, bool* wake_raw) {
	if (tty->mode == TTYM_ASCII) {
		tty_ascii_ring_push(tty, byte);
		*wake_raw = true;
		return;
	}

	keypacket_t pkt = {0};
	pkt.pressed = true;

	if (byte == '\n' || byte == '\r') {
		pkt.keycode = KEYCODE_ENTER;
	} else if (byte == '\b' || byte == 0x7f) {
		pkt.keycode = KEYCODE_BACKSPACE;
	} else if (byte == '\t') {
		pkt.keycode = KEYCODE_TAB;
	} else if (byte == 0x1b) {
		pkt.keycode = KEYCODE_ESCAPE;
	} else if (byte == 0x03) {
		pkt.keycode = KEYCODE_C;
		pkt.ctrl = true;
	} else if (byte == 0x04) {
		pkt.keycode = KEYCODE_D;
		pkt.ctrl = true;
	} else if (byte == 0x15) {
		pkt.keycode = KEYCODE_U;
		pkt.ctrl = true;
	} else if (byte == 0x07) {
		pkt.keycode = KEYCODE_NONE; return;
	} else if (byte >= 'a' && byte <= 'z') {
		pkt.keycode = (keycode_t)(KEYCODE_A + (byte - 'a'));
	} else if (byte >= 'A' && byte <= 'Z') {
		pkt.keycode = (keycode_t)(KEYCODE_A + (byte - 'A'));
		pkt.shift = true;
	} else if (byte >= '1' && byte <= '9') {
		pkt.keycode = (keycode_t)(KEYCODE_1 + (byte - '1'));
	} else if (byte == '0') {
		pkt.keycode = KEYCODE_0;
	} else {
		switch (byte) {
			case ' ':
				pkt.keycode = KEYCODE_SPACE;
				break;
			case '.':
				pkt.keycode = KEYCODE_PERIOD;
				break;
			case ',':
				pkt.keycode = KEYCODE_COMMA;
				break;
			case ';':
				pkt.keycode = KEYCODE_SEMICOLON;
				break;
			case '\'':
				pkt.keycode = KEYCODE_APOSTROPHE;
				break;
			case '-':
				pkt.keycode = KEYCODE_MINUS;
				break;
			case '=':
				pkt.keycode = KEYCODE_EQUALS;
				break;
			case '/':
				pkt.keycode = KEYCODE_SLASH;
				break;
			case '\\':
				pkt.keycode = KEYCODE_BACKSLASH;
				break;
			case '[':
				pkt.keycode = KEYCODE_LBRACKET;
				break;
			case ']':
				pkt.keycode = KEYCODE_RBRACKET;
				break;
			case '`':
				pkt.keycode = KEYCODE_BACKTICK;
				break;
			case '!':
				pkt.keycode = KEYCODE_1;
				pkt.shift = true;
				break;
			case '@': 
				pkt.keycode = KEYCODE_2;
				pkt.shift = true;
				break;
			case '#': 
				pkt.keycode = KEYCODE_3;
				pkt.shift = true;
				break;
			case '$': 
				pkt.keycode = KEYCODE_4;
				pkt.shift = true;
				break;
			case '%': 
				pkt.keycode = KEYCODE_5;
				pkt.shift = true;
				break;
			case '^': 
				pkt.keycode = KEYCODE_6;
				pkt.shift = true;
				break;
			case '&': 
				pkt.keycode = KEYCODE_7;
				pkt.shift = true;
				break;
			case '*': 
				pkt.keycode = KEYCODE_8;
				pkt.shift = true;
				break;
			case '(': 
				pkt.keycode = KEYCODE_9;
				pkt.shift = true;
				break;
			case ')': 
				pkt.keycode = KEYCODE_0;
				pkt.shift = true;
				break;
			case '_': 
				pkt.keycode = KEYCODE_MINUS;
				pkt.shift = true;
				break;
			case '+': 
				pkt.keycode = KEYCODE_EQUALS;
				pkt.shift = true;
				break;
			case '{': 
				pkt.keycode = KEYCODE_LBRACKET;
				pkt.shift = true;
				break;
			case '}': 
				pkt.keycode = KEYCODE_RBRACKET;
				pkt.shift = true;
				break;
			case '|': 
				pkt.keycode = KEYCODE_BACKSLASH;
				pkt.shift = true;
				break;
			case ':': 
				pkt.keycode = KEYCODE_SEMICOLON;
				pkt.shift = true;
				break;
			case '"': 
				pkt.keycode = KEYCODE_APOSTROPHE;
				pkt.shift = true;
				break;
			case '<': 
				pkt.keycode = KEYCODE_COMMA;
				pkt.shift = true;
				break;
			case '>': 
				pkt.keycode = KEYCODE_PERIOD;
				pkt.shift = true;
				break;
			case '?': 
				pkt.keycode = KEYCODE_SLASH;
				pkt.shift = true;
				break;
			case '~': 
				pkt.keycode = KEYCODE_BACKTICK;
				pkt.shift = true;
				break;
			default:
				return;
		}
	}

	if (tty->mode == TTYM_RAW) {
		tty_ring_push(tty, &pkt);
		*wake_raw = true;
		return;
	}

	(void)wake_raw;
}

static bool tty_ascii_decode_escape(tty_t* tty, keycode_t* out_kc) {
	*out_kc = KEYCODE_NONE;
	uint8_t len = tty->esc_len;
	uint8_t *b = tty->esc_buf;

	if (len < 2) {
		return false;
	}

	if (b[1] == 'O' && len == 3) {
		switch (b[2]) {
			case 'A':
				*out_kc = KEYCODE_UP;
				return true;
			case 'B':
				*out_kc = KEYCODE_DOWN;
				return true;
			case 'C':
				*out_kc = KEYCODE_RIGHT;
				return true;
			case 'D':
				*out_kc = KEYCODE_LEFT;
				return true;
			case 'H':
				*out_kc = KEYCODE_HOME;
				return true;
			case 'F':
				*out_kc = KEYCODE_END;
				return true;
			default:
				return true;
		}
	}

	if (b[1] == '[') {
		uint8_t fin = b[len - 1];
		if (!(fin >= 0x40 && fin <= 0x7E)) {
			return false;
		}
		
		if (len == 3) {
			switch (fin) {
				case 'A':
					*out_kc = KEYCODE_UP;
					break;
				case 'B':
					*out_kc = KEYCODE_DOWN;
					break;
				case 'C':
					*out_kc = KEYCODE_RIGHT;
					break;
				case 'D':
					*out_kc = KEYCODE_LEFT;
					break;
				case 'H':
					*out_kc = KEYCODE_HOME;
					break;
				case 'F':
					*out_kc = KEYCODE_END;
					break;
				case 'S':
					*out_kc = KEYCODE_PAGE_UP;
					break;
				case 'T':
					*out_kc = KEYCODE_PAGE_DOWN;
					break;
				default:
					break;
			}
			
			return true;
		}
		
		int num = 0;
		bool has = false;
		bool ok = true;
		
		for (uint8_t i = 2; i + 1 < len; i++) {
			char c = (char)b[i];
			if (c >= '0' && c <= '9') {
				num = num * 10 + (c - '0');
				has = true;
			} else if (c == ';') {
				ok = false;
			} else {
				ok = false;
			}
		}
		
		if (fin == 'R') {
			*out_kc = KEYCODE_NONE;
			return true;
		}
		
		if (ok && has && fin == '~') {
			switch (num) {
				case 3:
					*out_kc = KEYCODE_DELETE;
					break;
				case 5:
					*out_kc = KEYCODE_PAGE_UP;
					break;
				case 6:
					*out_kc = KEYCODE_PAGE_DOWN;
					break;
				case 7:
					*out_kc = KEYCODE_HOME;
					break;
				case 8:
					*out_kc = KEYCODE_END;
					break;
				case 11: 
					*out_kc = KEYCODE_F1;
					break;
				case 12: 
					*out_kc = KEYCODE_F2;
					break;
				case 13: 
					*out_kc = KEYCODE_F3;
					break;
				case 14: 
					*out_kc = KEYCODE_F4;
					break;
				case 15: 
					*out_kc = KEYCODE_F5;
					break;
				case 17: 
					*out_kc = KEYCODE_F6;
					break;
				case 18: 
					*out_kc = KEYCODE_F7;
					break;
				case 19: 
					*out_kc = KEYCODE_F8;
					break;
				case 20: 
					*out_kc = KEYCODE_F9;
					break;
				case 21: 
					*out_kc = KEYCODE_F10;
					break;
				default: 
					break;
			}
		}
		return true;
	}

	return true;
}

static void tty_ascii_flush_escape_literal(tty_t* tty, bool* wake_raw) {
	if (!tty->esc_pending) return;
	for (uint8_t i = 0; i < tty->esc_len; i++) {
		tty_emit_ascii_byte(tty, tty->esc_buf[i], wake_raw);
	}
	
	tty->esc_pending = false;
	tty->esc_len = 0;
}

typedef struct cooked_emit{
	keypacket_t pkt;
	bool valid;
} cooked_emit_t;

static void tty_ascii_feed_byte(
	tty_t* tty,
	uint8_t byte,
	bool* wake_raw,
    cooked_emit_t* cooked_out,
    size_t* cooked_n,
    size_t cooked_cap
) {
	*cooked_out = (cooked_emit_t){0};

	if (!tty->esc_pending) {
		if (byte == 0x1b) {
			tty->esc_pending = true;
			tty->esc_len = 0;
			tty->esc_buf[tty->esc_len++] = byte;
			return;
		}

		if (tty->mode == TTYM_COOKED) {
			keypacket_t pkt = {0};
			pkt.pressed = true;
			bool ok = true;
			if (byte == '\n' || byte == '\r') {
				pkt.keycode = KEYCODE_ENTER;
			} else if (byte == '\b' || byte == 0x7f) {
				pkt.keycode = KEYCODE_BACKSPACE;
			} else if (byte == '\t') {
				pkt.keycode = KEYCODE_TAB;
			} else if (byte == 0x03) {
				pkt.keycode = KEYCODE_C;
				pkt.ctrl = true;
			} else if (byte == 0x04) {
				pkt.keycode = KEYCODE_D;
				pkt.ctrl = true;
			} else if (byte == 0x15) {
				pkt.keycode = KEYCODE_U;
				pkt.ctrl = true;
			} else if (byte == 0x07) {
				ok = false;
			} else if (byte >= 'a' && byte <= 'z') {
				pkt.keycode = (keycode_t)(KEYCODE_A + (byte - 'a'));
			} else if (byte >= 'A' && byte <= 'Z') {
				pkt.keycode = (keycode_t)(KEYCODE_A + (byte - 'A'));
				pkt.shift = true;
			} else if (byte >= '1' && byte <= '9') {
				pkt.keycode = (keycode_t)(KEYCODE_1 + (byte - '1'));
			} else if (byte == '0') {
				pkt.keycode = KEYCODE_0;
			} else {
				switch (byte) {
					case ' ': 
						pkt.keycode = KEYCODE_SPACE;
						break;
					case '.': 
						pkt.keycode = KEYCODE_PERIOD;
						break;
					case ',': 
						pkt.keycode = KEYCODE_COMMA;
						break;
					case ';': 
						pkt.keycode = KEYCODE_SEMICOLON;
						break;
					case '\'':
						pkt.keycode = KEYCODE_APOSTROPHE;
						break;
					case '-':
						pkt.keycode = KEYCODE_MINUS;
						break;
					case '=':
						pkt.keycode = KEYCODE_EQUALS;
						break;
					case '/':
						pkt.keycode = KEYCODE_SLASH;
						break;
					case '\\':
						pkt.keycode = KEYCODE_BACKSLASH;
						break;
					case '[':
						pkt.keycode = KEYCODE_LBRACKET; break;
					case ']':
						pkt.keycode = KEYCODE_RBRACKET; break;
					case '`':
						pkt.keycode = KEYCODE_BACKTICK; break;
					case '!':
						pkt.keycode = KEYCODE_1;
						pkt.shift = true;
						break;
					case '@':
						pkt.keycode = KEYCODE_2;
						pkt.shift = true;
						break;
					case '#':
						pkt.keycode = KEYCODE_3;
						pkt.shift = true;
						break;
					case '$':
						pkt.keycode = KEYCODE_4;
						pkt.shift = true;
						break;
					case '%':
						pkt.keycode = KEYCODE_5;
						pkt.shift = true;
						break;
					case '^':
						pkt.keycode = KEYCODE_6;
						pkt.shift = true;
						break;
					case '&':
						pkt.keycode = KEYCODE_7;
						pkt.shift = true;
						break;
					case '*':
						pkt.keycode = KEYCODE_8;
						pkt.shift = true;
						break;
					case '(':
						pkt.keycode = KEYCODE_9;
						pkt.shift = true;
						break;
					case ')':
						pkt.keycode = KEYCODE_0;
						pkt.shift = true;
						break;
					case '_':
						pkt.keycode = KEYCODE_MINUS;
						pkt.shift = true;
						break;
					case '+':
						pkt.keycode = KEYCODE_EQUALS;
						pkt.shift = true;
						break;
					case '{':
						pkt.keycode = KEYCODE_LBRACKET;
						pkt.shift = true;
						break;
					case '}':
						pkt.keycode = KEYCODE_RBRACKET;
						pkt.shift = true;
						break;
					case '|':
						pkt.keycode = KEYCODE_BACKSLASH;
						pkt.shift = true;
						break;
					case ':':
						pkt.keycode = KEYCODE_SEMICOLON;
						pkt.shift = true;
						break;
					case '"':
						pkt.keycode = KEYCODE_APOSTROPHE;
						pkt.shift = true;
						break;
					case '<':
						pkt.keycode = KEYCODE_COMMA;
						pkt.shift = true;
						break;
					case '>':
						pkt.keycode = KEYCODE_PERIOD;
						pkt.shift = true;
						break;
					case '?':
						pkt.keycode = KEYCODE_SLASH;
						pkt.shift = true;
						break;
					case '~':
						pkt.keycode = KEYCODE_BACKTICK;
						pkt.shift = true;
						break;
					default:
						ok = false;
						break;
				}
			}
			
			if (ok && *cooked_n < cooked_cap) {
				cooked_out[*cooked_n].pkt = pkt;
				cooked_out[*cooked_n].valid = true;
				(*cooked_n)++;
			}
			
			return;
		}

		tty_emit_ascii_byte(tty, byte, wake_raw);
		return;
	}

	if (tty->esc_len < sizeof(tty->esc_buf)) {
		tty->esc_buf[tty->esc_len++] = byte;
	} else {
		tty->esc_pending = false;
		tty->esc_len = 0;
		return;
	}

	if (tty->esc_len == 2) {
		if (byte == '[' || byte == 'O') {
			return;
		}

		tty_ascii_flush_escape_literal(tty, wake_raw);
		return;
	}

	keycode_t kc = KEYCODE_NONE;
	bool complete = false;
	if (tty->esc_buf[1] == 'O') {
		complete = (tty->esc_len >= 3);
	} else if (tty->esc_buf[1] == '[') {
		uint8_t fin = tty->esc_buf[tty->esc_len - 1];
		complete = (fin >= 0x40 && fin <= 0x7E);
	} else {
		complete = true;
	}

	if (!complete) {
		return;
	}

	(void)tty_ascii_decode_escape(tty, &kc);
	tty->esc_pending = false;
	tty->esc_len = 0;

	if (kc == KEYCODE_NONE) {
		return;
	}

	if (tty->mode == TTYM_ASCII) {
		return;
	}

	if (tty->mode == TTYM_RAW) {
		keypacket_t pkt = {0};
		pkt.keycode = kc;
		pkt.pressed = true;
		tty_ring_push(tty, &pkt);
		*wake_raw = true;
		return;
	}

	if (tty->mode == TTYM_COOKED) {
		(void)cooked_out;
		(void)cooked_n;
		(void)cooked_cap;
		return;
	}
}

static void tty_thread(void) {
	tty_t* tty = tty_thread_boot_arg;
	tty_thread_boot_arg = nullptr;

	for (;;) {
		uint32_t flags = irq_save_disable();
		if (tty->stop) {
			irq_restore(flags);
			break;
		}

		handle_t h = tty->in_dvc;
		unsigned gen = tty->in_gen;
		tty_mode_t mode = tty->mode;
		tty_inmode_t in_mode = tty->in_mode;

		if (!h.ops) {
			wait_entry_t entry;
			wait_entry_init(&entry, sched_current());
			wait_queue_add(&tty->wake, &entry);
			task_block(sched_current());
			wait_queue_remove(&tty->wake, &entry);
			irq_restore(flags);
			continue;
		}

		if (h.inode) {
			inode_ref(h.inode);
		}

		irq_restore(flags);

		bool pushed = false;
		int n = 0;

		if (in_mode == TTY_INMODE_ASCII) {
			uint8_t cbuf[32];
			n = h.ops->read(h.impl, cbuf, sizeof(cbuf));

			if (h.inode) {
				inode_unref(h.inode);
			}

			cooked_emit_t cooked[32];
			size_t cooked_n = 0;

			flags = irq_save_disable();
			bool stale = tty->stop || gen != tty->in_gen;
			if (!stale && n > 0) {
				for (int i = 0; i < n; i++) {
					if (mode == TTYM_ASCII) {
						tty_ascii_ring_push(tty, cbuf[i]);
						pushed = true;
					} else {
						tty_ascii_feed_byte(tty, cbuf[i], &pushed, cooked, &cooked_n, 32);
					}
				}
				
				if (tty->esc_pending && tty->esc_len == 1 && n == 1) {
					if (mode == TTYM_COOKED) {
						// hi im nested...
						// (counts how many levels of nesting)
						// 6 levels of indents :)
						if (cooked_n < 32) {
							keypacket_t pkt = {0}; pkt.keycode = KEYCODE_ESCAPE; pkt.pressed = true;
							cooked[cooked_n].pkt = pkt; cooked[cooked_n].valid = true; cooked_n++;
						}
						
						tty->esc_pending = false; tty->esc_len = 0;
					} else {
						tty_ascii_flush_escape_literal(tty, &pushed);
					}
				}
				
				if (mode == TTYM_ASCII && tty->ascii_count > 0) {
					pushed = true;
				}
				
				if (mode == TTYM_RAW && tty->rcount > 0) {
					pushed = true;
				}
			}
			
			irq_restore(flags);

			if (!stale && mode == TTYM_COOKED) {
				for (size_t i = 0; i < cooked_n; i++) {
					if (cooked[i].valid) {
						tty_cooked_input(tty, &cooked[i].pkt);
					}
				}
			}
		} else {
			keypacket_t pkt;
			n = h.ops->read(h.impl, &pkt, sizeof(pkt));

			if (h.inode) {
				inode_unref(h.inode);
			}

			flags = irq_save_disable();
			bool stale = tty->stop || gen != tty->in_gen;
			if (!stale && n == (int)sizeof(pkt)) {
				if (mode == TTYM_RAW) {
					tty_ring_push(tty, &pkt);
					pushed = true;
				} else if (mode == TTYM_ASCII) {
					char c = keypacket_to_ascii(pkt);
					if (c && pkt.pressed) {
						tty_ascii_ring_push(tty, (uint8_t)c);
						pushed = true;
					}
				}
			}
			
			irq_restore(flags);

			if (!stale && n == (int)sizeof(pkt) && mode == TTYM_COOKED) {
				tty_cooked_input(tty, &pkt);
			}
		}

		if (pushed) {
			uint32_t wf = irq_save_disable();
			wait_queue_wake_all(&tty->rd_wait);
			irq_restore(wf);
		}

		if (n <= 0) {
			sched_schedule();
		}
	}

	tty->thread_done = true;
	task_do_exit(0);
}

int tty_start_thread(tty_t* tty) {
	tty_thread_boot_arg = tty;
	tty->thread_done = false;
	tty->thread = task_create(tty_thread);
	if (!tty->thread) {
		tty_thread_boot_arg = nullptr;
		tty->thread_done = true;
		return -1;
	}

	char name[TASK_NAME_MAX] = "tty";
	size_t n = tty_number_text(tty->tty_no, name + 3, sizeof(name) - 4);
	name[3 + n] = '\0';
	task_set_name(tty->thread, name);

	return 0;
}
