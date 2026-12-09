/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "mtrr.h"
#include "msr.h"

#include <kernel/irq.h>
#include <kernel/klog.h>
#include <stdint.h>

#define MSR_MTRR_CAP 0x000000FEu
#define MSR_MTRR_DEF_TYPE 0x000002FFu
#define MSR_MTRR_PHYS_BASE(i) (0x00000200u + ((i) * 2u))
#define MSR_MTRR_PHYS_MASK(i) (0x00000201u + ((i) * 2u))

#define MTRR_CAP_VCNT(cap) ((cap) & 0xFFu)
#define MTRR_CAP_WC (1u << 10)

#define MTRR_DEF_ENABLE (1u << 11)

#define MTRR_TYPE_UC 0u
#define MTRR_TYPE_WC 1u

#define MTRR_VALID (1u << 11)
#define MTRR_ADDR_MASK 0xFFFFF000u
#define MTRR_TYPE_MASK 0x7u

#define PAGE_MASK_ 0xFFFu
#define PAGE_SIZE_ 0x1000u

#define MTRR_MAX_RANGES 16

typedef struct mtrr_range {
	uint64_t start;
	uint64_t end;
	uint32_t type;

	uint32_t base_lo;
	uint32_t base_hi;
	uint32_t mask_lo;
	uint32_t mask_hi;
	uint8_t raw;
} mttr_range_t;

static void mtrr_cpuid(uint32_t leaf, uint32_t* a, uint32_t* b, uint32_t* c, uint32_t* d) {
	__asm__ __volatile__("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static int mtrr_supported(void) {
	uint32_t a;
	uint32_t b;
	uint32_t c;
	uint32_t d;

	mtrr_cpuid(0, &a, &b, &c, &d);
	(void)b;
	(void)c;
	
	if (a < 1) {
		return 0;
	}

	mtrr_cpuid(1, &a, &b, &c, &d);
	(void)a;
	(void)b;
	(void)c;

	return (d & (1u << 12)) != 0;
}

static void mtrr_flush(void) {
	__asm__ __volatile__("wbinvd" ::: "memory");
}

static int mtrr_push(struct mtrr_range* out, int* count, uint64_t start, uint64_t end, uint32_t type) {
	while (start < end) {
		uint64_t block = start ? (start & (~start + 1ull)) : (1ull << 32);

		while (block > end - start) {
			block >>= 1;
		}

		if (block == 0 || *count >= MTRR_MAX_RANGES) {
			return -1;
		}

		out[*count].start = start;
		out[*count].end = start + block;
		out[*count].type = type;
		out[*count].base_lo = 0;
		out[*count].base_hi = 0;
		out[*count].mask_lo = 0;
		out[*count].mask_hi = 0;
		out[*count].raw = 0;

		(*count)++;
		start += block;
	}

	return 0;
}

static int mtrr_push_raw(struct mtrr_range* out, int* count, const struct mtrr_range* range) {
	if (*count >= MTRR_MAX_RANGES) {
		return -1;
	}

	out[*count] = *range;
	(*count)++;
	return 0;
}

int mtrr_wc_add(uint32_t phys, uint64_t size) {
	uint64_t start = (uint64_t)phys & ~(uint64_t)PAGE_MASK_;
	uint64_t end = ((uint64_t)phys + size + PAGE_MASK_) & ~(uint64_t)PAGE_MASK_;

	if (size == 0 || end <= start || end > (1ull << 32)) {
		return -1;
	}

	if (!mtrr_supported()) {
		klog(KLOG_INFO, "mtrr: not supported, framebuffer stays uncached\n");
		return -1;
	}

	uint32_t cap_lo, cap_hi;
	rdmsr(MSR_MTRR_CAP, &cap_lo, &cap_hi);
	(void)cap_hi;

	int vcnt = (int)MTRR_CAP_VCNT(cap_lo);
	if (vcnt <= 0 || !(cap_lo & MTRR_CAP_WC)) {
		klog(KLOG_INFO, "mtrr: no write-combining variable ranges available\n");
		return -1;
	}

	if (vcnt > MTRR_MAX_RANGES) {
		vcnt = MTRR_MAX_RANGES;
	}

	uint32_t def_lo, def_hi;
	rdmsr(MSR_MTRR_DEF_TYPE, &def_lo, &def_hi);
	int default_uc = (def_lo & 0xFFu) == MTRR_TYPE_UC;
	struct mtrr_range cur[MTRR_MAX_RANGES];
	int cur_n = 0;

	for (int i = 0; i < vcnt; i++) {
		uint32_t base_lo, base_hi, mask_lo, mask_hi;
		rdmsr(MSR_MTRR_PHYS_BASE(i), &base_lo, &base_hi);
		rdmsr(MSR_MTRR_PHYS_MASK(i), &mask_lo, &mask_hi);

		if (!(mask_lo & MTRR_VALID)) {
			continue;
		}

		struct mtrr_range* r = &cur[cur_n++];
		r->base_lo = base_lo;
		r->base_hi = base_hi;
		r->mask_lo = mask_lo;
		r->mask_hi = mask_hi;
		r->raw = 1;
		r->type = base_lo & MTRR_TYPE_MASK;
		r->start = 0;
		r->end = 0;

		if (base_hi != 0 || mask_hi != 0) {
			continue;
		}

		uint32_t rsize = (uint32_t)(~(mask_lo & MTRR_ADDR_MASK) + 1u);
		if (rsize == 0) {
			continue;
		}

		uint64_t rstart = base_lo & MTRR_ADDR_MASK;
		if ((rstart & (rsize - 1u)) != 0) {
			continue;
		}

		r->start = rstart;
		r->end = rstart + rsize;
		r->raw = 0;
	}

	struct mtrr_range out[MTRR_MAX_RANGES];
	int out_n = 0;
	int have_wc = 0;

	for (int i = 0; i < cur_n; i++) {
		const struct mtrr_range* r = &cur[i];

		if (r->raw || r->end <= start || r->start >= end) {
			if (mtrr_push_raw(out, &out_n, r) != 0) {
				goto no_room;
			}

			continue;
		}

		if (r->start <= start && r->end >= end) {
			if (r->type == MTRR_TYPE_WC) {
				return 0;
			}

			if (r->type != MTRR_TYPE_UC) {
				if (mtrr_push_raw(out, &out_n, r) != 0) {
					goto no_room;
				}

				continue;
			}

			if (!default_uc) {
				if (r->start < start && mtrr_push(out, &out_n, r->start, start, r->type) != 0) {
					goto no_room;
				}

				if (end < r->end && mtrr_push(out, &out_n, end, r->end, r->type) != 0) {
					goto no_room;
				}
			}

			if (!have_wc) {
				if (mtrr_push(out, &out_n, start, end, MTRR_TYPE_WC) != 0) {
					goto no_room;
				}

				have_wc = 1;
			}

			continue;
		}

		if (r->type == MTRR_TYPE_UC) {
			klog(KLOG_WARN, "mtrr: framebuffer range straddles an uncached range\n");
			return -1;
		}

		if (mtrr_push_raw(out, &out_n, r) != 0) {
			goto no_room;
		}
	}

	if (!have_wc && mtrr_push(out, &out_n, start, end, MTRR_TYPE_WC) != 0) {
		goto no_room;
	}

	if (out_n > vcnt) {
		goto no_room;
	}

	uint32_t flags = irq_save_disable();
	mtrr_flush();

	for (int i = 0; i < vcnt; i++) {
		wrmsr(MSR_MTRR_PHYS_MASK(i), 0, 0);
	}

	for (int i = 0; i < out_n; i++) {
		if (out[i].raw) {
			wrmsr(MSR_MTRR_PHYS_BASE(i), out[i].base_lo, out[i].base_hi);
			wrmsr(MSR_MTRR_PHYS_MASK(i), out[i].mask_lo, out[i].mask_hi);
		} else {
			uint64_t rsize = out[i].end - out[i].start;
			uint32_t base_lo = (uint32_t)out[i].start | out[i].type;
			uint32_t mask_lo = (uint32_t)(~(rsize - 1) & MTRR_ADDR_MASK) | MTRR_VALID;

			wrmsr(MSR_MTRR_PHYS_BASE(i), base_lo, 0);
			wrmsr(MSR_MTRR_PHYS_MASK(i), mask_lo, 0);
		}
	}

	mtrr_flush();

	irq_restore(flags);

	klog(
		KLOG_INFO,
		"mtrr: fb phys 0x%x size %u KiB write-combining (%d ranges)\n",
		(uint32_t)start,
		(uint32_t)((end - start) >> 10),
		out_n
	);

	return 0;

no_room:
	klog(
		KLOG_WARN,
		"mtrr: need %d variable ranges, only %d available; framebuffer stays uncached\n",
		out_n, vcnt
	);

	return -1;
}
