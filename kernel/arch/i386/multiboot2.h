/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef MULTIBOOT2_HEADER
#define MULTIBOOT2_HEADER 1

#define MULTIBOOT2_HEADER_MAGIC 0xe85250d6
#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36d76289

#define MULTIBOOT2_TAG_ALIGN 8
#define MULTIBOOT2_TAG_TYPE_END 0
#define MULTIBOOT2_TAG_TYPE_MMAP 6
#define MULTIBOOT2_TAG_TYPE_MODULE 3
#define MULTIBOOT2_TAG_TYPE_CMDLINE 1
#define MULTIBOOT2_TAG_TYPE_BOOT_LOADER_NAME 2
#define MULTIBOOT2_TAG_TYPE_FRAMEBUFFER 8

#define MULTIBOOT2_MMAP_AVAILABLE 1

#define MULTIBOOT2_FRAMEBUFFER_TYPE_INDEXED 0
#define MULTIBOOT2_FRAMEBUFFER_TYPE_RGB 1
#define MULTIBOOT2_FRAMEBUFFER_TYPE_EGA_TEXT 2

#ifndef ASM_FILE

#include <stdint.h>

typedef struct multiboot2_info {
	uint32_t total_size;
	uint32_t reserved;
} multiboot2_info_t;

typedef struct multiboot2_tag {
	uint32_t type;
	uint32_t size;
} multiboot2_tag_t;

typedef struct multiboot2_tag_mmap {
	uint32_t type;
	uint32_t size;
	uint32_t entry_size;
	uint32_t entry_version;
} multiboot2_tag_mmap_t;

typedef struct multiboot2_mmap_entry {
	uint64_t addr;
	uint64_t len;
	uint32_t type;
	uint32_t zero;
} multiboot2_mmap_entry_t;

typedef struct multiboot2_tag_module {
	uint32_t type;
	uint32_t size;
	uint32_t mod_start;
	uint32_t mod_end;
	char cmdline[0];
} multiboot2_tag_module_t;

typedef struct multiboot2_color {
	uint8_t red;
	uint8_t green;
	uint8_t blue;
} multiboot2_color_t;

typedef struct multiboot2_tag_framebuffer {
	uint32_t type;
	uint32_t size;
	uint64_t framebuffer_addr;
	uint32_t framebuffer_pitch;
	uint32_t framebuffer_width;
	uint32_t framebuffer_height;
	uint8_t framebuffer_bpp;
	uint8_t framebuffer_type;
	uint16_t reserved;
	union {
		struct {
			uint16_t framebuffer_palette_num_colors;
			multiboot2_color_t framebuffer_palette[0];
		};
		
		struct {
			uint8_t framebuffer_red_field_position;
			uint8_t framebuffer_red_mask_size;
			uint8_t framebuffer_green_field_position;
			uint8_t framebuffer_green_mask_size;
			uint8_t framebuffer_blue_field_position;
			uint8_t framebuffer_blue_mask_size;
		};
	};
} multiboot2_tag_framebuffer_t;

#endif

#endif
