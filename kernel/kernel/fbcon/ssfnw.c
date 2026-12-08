/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <kernel/memman/slab.h>
#define _STDINT_H
#define _UINT64_T

typedef struct ssfn_blk {
	uint32_t size;
	uint32_t pad;
} ssfn_blk_t;

static void* ssfn_krealloc(void* old, size_t n) {
	ssfn_blk_t* ob = old ? (ssfn_blk_t*)old - 1 : NULL;

	if (n == 0) {
		if (ob) {
			kfree(ob);
		}
		
		return NULL;
	}

	ssfn_blk_t* nb = kmalloc((uint32_t)(n + sizeof(*nb)), sizeof(uint64_t));
	if (!nb) {
		return NULL;
	}
	
	nb->size = (uint32_t)n;

	if (ob) {
		memcpy(nb + 1, ob + 1, ob->size < n ? ob->size : n);
		kfree(ob);
	}
	
	return nb + 1;
}

static void ssfn_kfree(void* p) {
	if (p) {
		kfree((ssfn_blk_t*)p - 1);
	}
}

#define SSFN_IMPLEMENTATION
#define SSFN_memcmp memcmp
#define SSFN_memset memset
#define SSFN_realloc ssfn_krealloc
#define SSFN_free ssfn_kfree
#include <ssfn.h>