#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <ramcast.h>
#include "ramcast_internal.h"

/* Global Shared State Definitions */
uint8_t *mem_pool = NULL;
size_t mem_pool_total = 0;
uint8_t *mem_current_floor = NULL;
struct mem_island_s *island_head = NULL;
mem_block_t *fast_head = NULL;
int in_mem_check = 0;

MEM_ATTR_COLD void Mem_Init(void) {
	uintptr_t audit_start;
	size_t audit_size;
	
	if (mem_pool) return;

	/* Perform memory scavenger audit */
	ram_audit(&audit_start, &audit_size);
	
	if (MEM_UNLIKELY(audit_size == 0)) {
		RAMCAST_ERROR(1, "Mem_Init: Audit failed. No memory available!\n");
		return;
	}

	/* Audit provides a aligned start address */
	mem_pool = (uint8_t *)audit_start;
	mem_pool_total = audit_size;
	mem_current_floor = mem_pool;
	island_head = NULL;

	/* Initialize Store Queues: Map both SQ0 and SQ1 to Main RAM Area */
	SH4_QACR0 = SH4_QACR_AREA_RAM; 
	SH4_QACR1 = SH4_QACR_AREA_RAM;

	RAMCAST_LOG("ramcast: Memory scavenger claimed %zu KB at 0x%08x\n", 
			   audit_size / 1024, (unsigned int)audit_start);
}

MEM_ATTR_COLD void Mem_InitManagedHeap(size_t size) {
	if (MEM_UNLIKELY(!mem_pool)) Mem_Init();
	if (fast_head) return; /* Already initialized */

	if (size == 0) size = DEFAULT_SYSTEM_HEAP_SIZE;

	/* Create the default 'System' island for managed heap allocations (RC_TAG_NONE) */
	mem_island_t sys = Mem_CreateIsland("System", size, RC_TAG_NONE);
	if (MEM_LIKELY(sys)) {
		sys->strategy = MEM_STRATEGY_MANAGED;
		
		/* Initialize the 'fast_head' managed heap within this island */
		fast_head = (mem_block_t *)sys->base;
		memset(fast_head, 0, sizeof(mem_block_t));
		fast_head->size = sys->size - sizeof(mem_block_t);
		fast_head->free = 1;
		fast_head->magic = MEM_BLOCK_MAGIC;
		fast_head->sentinel = MEM_BLOCK_SENTINEL;
		
		RAMCAST_LOG("ramcast: 'System' island (%s) initialized for managed heap.\n", 
				   mem_format_size(size));
	}
}

/* Optimized Memory Operations Wrappers */
void MEM_ATTR_HOT Mem_Set(void *dest, int val, size_t size) {
	if (MEM_UNLIKELY(!dest)) return;
	mem_zero_fast(dest, size);
}

void MEM_ATTR_HOT Mem_Copy(void *dest, const void *src, size_t size) {
	if (MEM_UNLIKELY(!dest || !src)) return;
	mem_copy_fast(dest, src, size);
}

void MEM_ATTR_HOT Mem_Move(void *dest, const void *src, size_t size) {
	if (MEM_UNLIKELY(!dest || !src)) return;
#ifdef WITH_LIBFASTMEM
	extern void memmove_fast(void *dest, const void *src, size_t size);
	memmove_fast(dest, src, size);
#else
	memmove(dest, src, size);
#endif
}

void MEM_ATTR_HOT Mem_ZeroSQ(void *dest, size_t size) {
	/* Requirements check */
	if (MEM_UNLIKELY(!dest || (size & 31) || ((uintptr_t)dest & 31))) {
		Mem_Zero(dest, size);
		return;
	}

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Fallback to fast memset */
	Mem_Zero(dest, size);
#else
	/* Real Hardware: Use Store Queues */
	volatile uint32_t *d = (volatile uint32_t *)SH4_SQ0;
	size_t count = size >> 5;

	/* Setup SQ for zeroing - 8 x 32-bit zeros */
	d[0] = d[1] = d[2] = d[3] = 0;
	d[4] = d[5] = d[6] = d[7] = 0;

	uint8_t *ptr = (uint8_t *)dest;
	while (count--) {
		ram_sq_flush(ptr);
		ptr += 32;
	}
	
	/* Memory barrier to ensure SQ is finished */
	SH4_SYNCO();
#endif
}

void MEM_ATTR_HOT Mem_EraseTag(int tag) {
	if (tag == RC_TAG_NONE) return;

	/* 1. Wipe and Free in Managed Heap */
	mem_block_t *curr = fast_head;
	while (curr) {
		if (!curr->free && curr->tag == tag) {
			void *data_ptr = (void *)(curr + 1);
			
			/* Wipe before freeing, but preserve canary to avoid crash in Mem_Free */
			size_t wipe_size = curr->size;

			#if MEM_CANARY_ENABLED
			if (wipe_size >= MEM_CANARY_SIZE) wipe_size -= MEM_CANARY_SIZE;
			#endif

			Mem_ZeroSQ(data_ptr, wipe_size);
			
			/* Kill cache ghosts so subsequent reads see the zeros */
			ram_cache_inval(data_ptr, wipe_size);
			
			/* Now free it */
			Mem_Free(data_ptr);
			
			curr = fast_head; 
			continue;
		}
		curr = curr->next;
	}

	/* 2. Wipe and Reset Islands with this tag */
	struct mem_island_s *isl = island_head;
	while (isl) {
		if (isl->tag == tag && isl->magic == MEM_ISLAND_MAGIC) {
			Mem_EraseIsland(isl);
		}
		isl = isl->next;
	}
}

void MEM_ATTR_HOT Mem_CopySQ(void *dest, const void *src, size_t size) {
	/* Requirements check */
	if (MEM_UNLIKELY(!dest || !src || (size & 31) || 
	                ((uintptr_t)dest & 31) || ((uintptr_t)src & 31))) {
		Mem_Copy(dest, src, size);
		return;
	}

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Fallback to fast memcpy */
	Mem_Copy(dest, src, size);
#else
	/* Real Hardware: Store Queue Burst */
	volatile uint32_t *d = (volatile uint32_t *)SH4_SQ0;
	const uint32_t *s = (const uint32_t *)src;
	size_t count = size >> 5;

	uint8_t *ptr = (uint8_t *)dest;
	while (count--) {
		/* Load 32 bytes into registers */
		uint32_t r0 = s[0]; uint32_t r1 = s[1]; uint32_t r2 = s[2]; uint32_t r3 = s[3];
		uint32_t r4 = s[4]; uint32_t r5 = s[5]; uint32_t r6 = s[6]; uint32_t r7 = s[7];

		/* Write to Store Queue 0 */
		d[0] = r0; d[1] = r1; d[2] = r2; d[3] = r3;
		d[4] = r4; d[5] = r5; d[6] = r6; d[7] = r7;

		ram_sq_flush(ptr);

		ptr += 32;
		s += 8;
	}
	
	/* Ensure all SQ writes are flushed to RAM */
	SH4_SYNCO();
#endif
}
