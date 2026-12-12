/* SPDX-License-Identifier: GPL-2.0-or-later */

#define KERNEL_VIRTUAL_OFFSET 0xC0000000
#define PHYS(x) ((x) - KERNEL_VIRTUAL_OFFSET)

.set MB2_MAGIC, 0xe85250d6
.set MB2_ARCH, 0
.set MB2_LEN, (mb2_header_end - mb2_header_start)
.set MB2_CHECKSUM, -(MB2_MAGIC + MB2_ARCH + MB2_LEN)

.section .multiboot
.align 8
mb2_header_start:
.long MB2_MAGIC
.long MB2_ARCH
.long MB2_LEN
.long MB2_CHECKSUM

# framebuffer request
.align 8
.short 5
.short 0
.long 20
.long 1280 # fb width
.long 720 # fb height
.long 32 # requested depth

.align 8
.short 0
.short 0
.long 8
mb2_header_end:

.section .bss
.align 16
stack_bottom:
.skip 16384
.global stack_top
stack_top:

.align 4096
.global boot_page_dir
boot_page_dir:
.skip 4096

.align 4096
.global boot_page_table
boot_page_table:
.skip 4096

.align 4096
boot_identity_tables:
.skip 4096 * 3

.section .text
.global _start
.type _start, @function
_start:
	cld                         /* Multiboot entry may leave DF set */
	movl %ebx, %esi

	/* zero out page directory */
	movl $PHYS(boot_page_dir), %edi
	movl $1024, %ecx
	xorl %eax, %eax
	rep stosl

	/* zero out page table */
	movl $PHYS(boot_page_table), %edi
	movl $1024, %ecx
	xorl %eax, %eax
	rep stosl

	/* fill boot_page_table: map 4MB starting at physical 0 */
	movl $PHYS(boot_page_table), %edi
	movl $0x00000003, %eax  /* physical 0, present+writable */
	movl $1024, %ecx
.fill_table:
	movl %eax, (%edi)
	addl $4096, %eax        /* next 4KB page */
	addl $4, %edi           /* next entry */
	loop .fill_table

	/* point entry 0 (identity map) and entry 768 (upper half) at boot_page_table */
	movl $PHYS(boot_page_table), %eax
	orl $0x03, %eax
	movl %eax, PHYS(boot_page_dir)
	movl %eax, PHYS(boot_page_dir) + 768 * 4

	movl $PHYS(boot_identity_tables), %edi
	movl $0x00400003, %eax
	movl $3072, %ecx
.fill_identity:
	movl %eax, (%edi)
	addl $4096, %eax
	addl $4, %edi
	loop .fill_identity

	movl $PHYS(boot_identity_tables) + 0x03, %eax
	movl %eax, PHYS(boot_page_dir) + 1 * 4
	addl $4096, %eax
	movl %eax, PHYS(boot_page_dir) + 2 * 4
	addl $4096, %eax
	movl %eax, PHYS(boot_page_dir) + 3 * 4

	/* Recursively map the page directory so all page tables are addressable. */
	movl $PHYS(boot_page_dir), %eax
	orl $0x03, %eax
	movl %eax, PHYS(boot_page_dir) + 1023 * 4

	/* load cr3 */
	movl $PHYS(boot_page_dir), %eax
	movl %eax, %cr3

	/* enable paging */
	movl %cr0, %eax
	orl $0x80000000, %eax
	movl %eax, %cr0

	/* jump to high memory */
	lea high_mem, %eax
	jmp *%eax

high_mem:
	/* now in high memory, safe to use virtual addresses */
	cld                         /* establish the kernel C ABI's DF=0 invariant */
	movl $stack_top, %esp

	/* initialize GDT */
	call gdt_init
	call sysenter_init

	call _init

	/* initialize the PMM */
	push %esi
	call pmm_init
	add $4, %esp

	push %esi
	call fb_init
	add $4, %esp

	/* initialize interrupts */
	call pic_init
	call idt_init

	call tss_init

	/* initialize virtual memory management */
	call vmm_init
	call vmalloc_init

	call kearly
	call kernel_main

	cli
1:  hlt
	jmp 1b
.size _start, . - _start
