#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <ramcast/ramcast.h>

/* Global Shared State Definitions */
uint8_t *ramcast_pool = NULL;
size_t ramcast_pool_total = 0;
uint8_t *ramcast_current_floor = NULL;
struct ramcast_island_s *ramcast_island_head = NULL;
struct ramcast_island_s *ramcast_island_tail = NULL;
ramcast_block_t *ramcast_fast_head = NULL;
uint8_t *ramcast_managed_heap_end = NULL;
int ramcast_in_mem_check = 0;
void (*ramcast_print_func)(const char *, ...) = NULL;

#ifdef PLATFORM_LINUX
pthread_mutex_t managed_mutex;
#else
int ram_irq_depth = 0;
uint32_t ram_irq_saved_sr = 0;
#endif

void Mem_SetPrintFunc(void (*func)(const char *, ...)) {
	ramcast_print_func = func;
}

/* Configuration Globals */
size_t ramcast_stack_margin = RAMCAST_DEFAULT_STACK_MARGIN;

void Mem_SetStackSafetyMargin(size_t size) {
	if (ramcast_pool) {
		RAMCAST_LOG("ramcast: Warning - Mem_SetStackSafetyMargin called after initialization. Ignored.\n");
		return;
	}
	ramcast_stack_margin = size;
}

RAMCAST_ATTR_COLD void Mem_Init(size_t initial_size) {
	uintptr_t audit_start;
	size_t audit_size;
	
	if (ramcast_pool) return;

	/* Perform memory scavenger audit with configured stack margin and requested size */
	ramcast_audit(&audit_start, &audit_size, ramcast_stack_margin, initial_size);
	
	if (RAMCAST_UNLIKELY(audit_size == 0)) {
		RAMCAST_ERROR(1, "Mem_Init: Audit failed. No memory available!\n");
		return;
	}

	/* Audit provides a aligned start address */
	ramcast_pool = (uint8_t *)audit_start;
	ramcast_pool_total = audit_size;
	ramcast_current_floor = ramcast_pool;
	ramcast_island_head = NULL;
	ramcast_island_tail = NULL;

#ifdef PLATFORM_DREAMCAST
	/* Do NOT touch QACR0/QACR1 here — Mem_Init does not use Store Queues.
	 *
	 * Every SQ operation in ramcast (ZeroSQ, CopySQ, CopyVRAM, Set32,
	 * Upload8to16) saves/restores QACR individually, so there is no need
	 * to set a "default" mapping at init time.
	 *
	 * Per SH-4 manual section 4.6:
	 *   - QACR initial value is UNDEFINED after power-on/reset
	 *   - QACR cannot be accessed while SQ functions are stopped (MSTP6)
	 *   - Bits [31:5] and [1:0] are reserved (must write 0, read as 0)
	 *
	 * Writing QACR here would serve no purpose and could clobber a
	 * configuration set by KOS boot code. Leave them alone. */
#endif

	RAMCAST_LOG("[RAMCAST] Initializing heap (%u MB)... Canary: %s\n", 
		(unsigned int)(ramcast_pool_total / RAMCAST_MB(1)),
#if RAMCAST_CANARY_ENABLED
		"ENABLED"
#else
		"DISABLED"
#endif
	);

#ifdef PLATFORM_LINUX
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&managed_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
#endif
}

RAMCAST_ATTR_COLD void Mem_InitEx(void *start, size_t size) {
	if (ramcast_pool) return;

	if (RAMCAST_UNLIKELY(!start || size < RAMCAST_KB(64))) {
		RAMCAST_ERROR(1, "Mem_InitEx: Invalid pool (start=%p, size=%zu)\n",
		              (void *)start, size);
		return;
	}

	ramcast_pool = (uint8_t *)start;
	ramcast_pool_total = size;
	ramcast_current_floor = ramcast_pool;
	ramcast_island_head = NULL;
	ramcast_island_tail = NULL;

	RAMCAST_LOG("[RAMCAST] Initializing via Mem_InitEx (%s @ %p)... Canary: %s\n", 
		ramcast_format_size(size),
		(void *)start,
#if RAMCAST_CANARY_ENABLED
		"ENABLED"
#else
		"DISABLED"
#endif
	);

#ifdef PLATFORM_LINUX
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&managed_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
#endif
}

RAMCAST_ATTR_COLD void Mem_InitManagedHeap(size_t size) {
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(0);
	if (ramcast_fast_head) return; /* Already initialized */

	if (size == 0) size = RAMCAST_DEFAULT_SYSTEM_HEAP_SIZE;

	/* Create the default 'System' island for managed heap allocations (RC_TAG_NONE) */
	ramcast_island_t sys = Mem_CreateIsland("System", size, RC_TAG_NONE, ISL_STATIC);
	if (RAMCAST_LIKELY(sys)) {
		sys->strategy = MEM_STRATEGY_MANAGED;
		
		/* Initialize the 'ramcast_fast_head' managed heap within this island */
		ramcast_fast_head = (ramcast_block_t *)sys->base;
		ramcast_managed_heap_end = (uint8_t *)ramcast_fast_head + sys->size;
		memset(ramcast_fast_head, 0, sizeof(ramcast_block_t));
		ramcast_fast_head->size = sys->size - sizeof(ramcast_block_t);
		ramcast_fast_head->free = 1;
		ramcast_fast_head->magic = RAMCAST_BLOCK_MAGIC;
		ramcast_fast_head->sentinel = RAMCAST_BLOCK_SENTINEL;
		
		RAMCAST_LOG("ramcast: 'System' island (%s) initialized for managed heap.\n", 
				   ramcast_format_size(size));
	}
}

/* Optimized Memory Operations Wrappers */
void *RAMCAST_ATTR_HOT Mem_Set(void *dest, int val, size_t size) {
	if (RAMCAST_UNLIKELY(!dest)) return NULL;
	ramcast_mem_set_fast(dest, val, size);
	return dest;
}

void *RAMCAST_ATTR_HOT Mem_Copy(void *dest, const void *src, size_t size) {
	if (RAMCAST_UNLIKELY(!dest || !src)) return dest;
	ramcast_mem_copy_fast(dest, src, size);
	return dest;
}

void *RAMCAST_ATTR_HOT Mem_Move(void *dest, const void *src, size_t size) {
	if (RAMCAST_UNLIKELY(!dest || !src)) return dest;
#if defined(WITH_SH4ZAM)
	shz_memmove(dest, src, size);
#elif defined(WITH_LIBFASTMEM)
	extern void memmove_fast(void *dest, const void *src, size_t size);
	memmove_fast(dest, src, size);
#else
	memmove(dest, src, size);
#endif
	return dest;
}

/*
 * Pure-assembly SQ flush — immune to GCC SH-4 literal pool misplacement bug.
 * Defined in src/sh4/core.S.
 */
#ifdef PLATFORM_DREAMCAST
extern void ram_sq_flush_real(const void *addr);
#else
#define ram_sq_flush_real(addr) ((void)(addr))
#endif

void RAMCAST_ATTR_HOT Mem_ZeroSQ(void *dest, size_t size) {
	/* Requirements check */
	if (RAMCAST_UNLIKELY(!dest || (size & 31) || ((uintptr_t)dest & 31))) {
		Mem_Zero(dest, size);
		return;
	}

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Fallback to fast memset */
	Mem_Zero(dest, size);
#else
	/* Real Hardware: Use Store Queues */
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
	RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
	size_t count = size >> 5;

	/* Setup SQ for zeroing - 8 x 32-bit zeros */
	d[0] = d[1] = d[2] = d[3] = 0;
	d[4] = d[5] = d[6] = d[7] = 0;

	uint8_t *ptr = (uint8_t *)dest;
	while (count--) {
		ram_sq_flush_real(ptr);
		ptr += 32;
	}
	
	/* Memory barrier to ensure SQ is finished BEFORE restoring QACR */
	RAMCAST_BARRIER();

	/* Invalidate destination cache lines — SQ bypasses cache, so stale
	 * cached data would be seen by the CPU on reads. */
	ram_cache_inval(dest, size);

	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
#endif
}

void * RAMCAST_ATTR_HOT Mem_Set32(void *dest, uint32_t val, size_t count) {
	/* Hardware acceleration if 32-byte aligned */
#ifdef RAMCAST_USE_SQ
	size_t size = count * 4;
	if (count >= 8 && ((uintptr_t)dest & 31) == 0) {
		uint32_t old_qacr0 = RAMCAST_QACR0;
		uint32_t old_qacr1 = RAMCAST_QACR1;

		RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
		RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

		volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
		size_t sq_count = size >> 5;

		/* Setup SQ with the 32-bit value */
		d[0] = d[1] = d[2] = d[3] = val;
		d[4] = d[5] = d[6] = d[7] = val;

		void *sq_start = dest;
		uint8_t *ptr = (uint8_t *)dest;
		while (sq_count--) {
			ram_sq_flush_real(ptr);
			ptr += 32;
		}
		
		/* Memory barrier */
		RAMCAST_BARRIER();

		/* Invalidate SQ-written region — SQ bypasses cache */
		ram_cache_inval(sq_start, (size_t)(ptr - (uint8_t *)sq_start));

		RAMCAST_QACR0 = old_qacr0;
		RAMCAST_QACR1 = old_qacr1;

		/* Handle remainder */
		dest = ptr;
		count = (size & 31) >> 2;
	}
#endif

	/* Standard fallback loop */
	uint32_t *p = (uint32_t *)dest;
	while (count--) {
		*p++ = val;
	}
	return dest;
}

void *RAMCAST_ATTR_HOT Mem_Set16(void *dest, uint16_t val, size_t count) {
	uintptr_t addr = (uintptr_t)dest;
	
	/* Optimization: If aligned and enough count, pack to 32-bit and use Mem_Set32 */
	if (count >= 4 && (addr & 1) == 0) {
		uint32_t val32 = ((uint32_t)val << 16) | val;
		
		/* Handle initial 16-bit unalignment to reach 32-bit alignment */
		if (addr & 2) {
			*(uint16_t *)dest = val;
			dest = (void *)(addr + 2);
			count--;
		}
		
		size_t count32 = count >> 1;
		if (count32 > 0) {
			Mem_Set32(dest, val32, count32);
			dest = (void *)((uintptr_t)dest + (count32 * 4));
			count &= 1;
		}
	}

	/* Remainder loop */
	uint16_t *p = (uint16_t *)dest;
	while (count--) {
		*p++ = val;
	}
	return dest;
}

void *RAMCAST_ATTR_HOT Mem_Set8(void *dest, uint8_t val, size_t count) {
	return Mem_Set(dest, (int)val, count);
}

void RAMCAST_ATTR_HOT Mem_EraseTag(int tag) {
	if (tag == RC_TAG_NONE) return;
	RAMCAST_LOCK();

	/* 1. Wipe and Free in Managed Heap — collect then free (avoids O(n²)) */
	void *ptrs[RAMCAST_FREETAG_MAX_BATCH];
	size_t sizes[RAMCAST_FREETAG_MAX_BATCH];
	int count = 0;

	ramcast_block_t *curr = ramcast_fast_head;
	while (curr && count < RAMCAST_FREETAG_MAX_BATCH) {
		if (!curr->free && curr->tag == tag) {
			ptrs[count] = curr + 1;
			sizes[count] = curr->size;
			count++;
		}
		curr = curr->next;
	}

	for (int i = 0; i < count; i++) {
		size_t wipe_size = sizes[i];
#if RAMCAST_CANARY_ENABLED
		if (wipe_size >= RAMCAST_CANARY_SIZE) wipe_size -= RAMCAST_CANARY_SIZE;
#endif
		Mem_ZeroSQ(ptrs[i], wipe_size);
		ramcast_free_locked(ptrs[i]);
	}

	if (count >= RAMCAST_FREETAG_MAX_BATCH)
		RAMCAST_LOG("[RAMCAST WARN] Mem_EraseTag(%d): hit batch limit (%d)\n", tag, RAMCAST_FREETAG_MAX_BATCH);

	/* 2. Wipe and Reset Islands with this tag */
	struct ramcast_island_s *isl = ramcast_island_head;
	while (isl) {
		if (isl->tag == tag && isl->magic == RAMCAST_ISLAND_MAGIC) {
			Mem_EraseIsland(isl);
		}
		isl = isl->next;
	}
	RAMCAST_UNLOCK();
}

void RAMCAST_ATTR_HOT Mem_CopySQ(void *dest, const void *src, size_t size) {
	/* Requirements check */
	if (RAMCAST_UNLIKELY(!dest || !src || (size & 31) || 
	                ((uintptr_t)dest & 31) || ((uintptr_t)src & 31))) {
		Mem_Copy(dest, src, size);
		return;
	}

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Fallback to fast memcpy */
	Mem_Copy(dest, src, size);
#else
	/* Real Hardware: Store Queue Burst */
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
	RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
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

		ram_sq_flush_real(ptr);

		ptr += 32;
		s += 8;
	}
	/* Memory barrier ensures SQ finishes before restoring QACR */
	RAMCAST_BARRIER();

	/* Invalidate destination — SQ bypasses cache, CPU would see stale data */
	ram_cache_inval(dest, size);

	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
#endif
}

void RAMCAST_ATTR_HOT Mem_CopyVRAM(void *dest, const void *src, size_t size) {
	/* Requirements check */
	if (RAMCAST_UNLIKELY(!dest || !src || (size & 31) || 
	                ((uintptr_t)dest & 31) || ((uintptr_t)src & 31))) {
		Mem_Copy(dest, src, size);
		return;
	}

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Fallback to fast memcpy */
	Mem_Copy(dest, src, size);
#else
	/* Real Hardware: Store Queue Burst to VRAM (Area 4) */
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	/* Map SQs to the area of the destination address (usually Area 4) */
	uint32_t area_bits = ((((uint32_t)dest) >> 26) << 2) & 0x1c;
	RAMCAST_QACR0 = area_bits;
	RAMCAST_QACR1 = area_bits;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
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

		ram_sq_flush_real(ptr);

		ptr += 32;
		s += 8;
	}
	
	/* Ensure all SQ writes are finished BEFORE restoring QACR */
	RAMCAST_BARRIER();

	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
#endif
}

void Mem_Upload8to16(
	void *vram_dest,
	const void *src_8bpp,
	int width, int height,
	int dest_stride,
	const uint16_t *lut_rgb565
) {
	if (RAMCAST_UNLIKELY(!vram_dest || !src_8bpp || !lut_rgb565)) return;

#ifndef RAMCAST_USE_SQ
	/* Emulator Mode: Simple slow fallback */
	uint16_t *dst = (uint16_t *)vram_dest;
	const uint8_t *src = (const uint8_t *)src_8bpp;
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			dst[y * dest_stride + x] = lut_rgb565[src[y * width + x]];
		}
	}
#else
	/* Real Hardware: Optimized 8bpp to RGB565 SQ Upload with Stride Support */
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	/* Map SQs to the area of the destination address (Area 4) */
	uint32_t area_bits = ((((uint32_t)vram_dest) >> 26) << 2) & 0x1c;
	RAMCAST_QACR0 = area_bits;
	RAMCAST_QACR1 = area_bits;

	volatile uint32_t *sq_base = (volatile uint32_t *)RAMCAST_SQ0;
	uint32_t dest_addr_base = (uint32_t)vram_dest;

	for (int y = 0; y < height; y++) {
		const uint32_t *src_row = (const uint32_t *)((const uint8_t *)src_8bpp + (y * width));
		uint32_t line_dest = dest_addr_base + (y * dest_stride * 2); /* Correct stride! */

		/* Process 16 pixels per inner loop (32 bytes = 1 SQ flush)
		 * Uses ram_sq_flush_real() (pure assembly from src/sh4/core.S) which is
		 * immune to the GCC SH-4 literal pool misplacement bug.
		 * Also uses decrementing while() for defense-in-depth — backward-only
		 * branches prevent the compiler from placing literals in fall-through.
		 */
			int count = width >> 4;
			uint32_t block_offset = line_dest;
			while (count--) {
				volatile uint32_t *sq_ptr = (volatile uint32_t *)(sq_base + ((block_offset & 0x20) >> 2));

				uint32_t s0 = src_row[0];
				uint32_t s1 = src_row[1];
				uint32_t s2 = src_row[2];
				uint32_t s3 = src_row[3];
				src_row += 4;

				/* Convert 16 pixels (4 x 32-bit source values) to 8 x 32-bit SQ values */
				sq_ptr[0] = (lut_rgb565[(uint8_t)(s0 >> 8)] << 16) | lut_rgb565[(uint8_t)s0];
				sq_ptr[1] = (lut_rgb565[(uint8_t)(s0 >> 24)] << 16) | lut_rgb565[(uint8_t)(s0 >> 16)];
				sq_ptr[2] = (lut_rgb565[(uint8_t)(s1 >> 8)] << 16) | lut_rgb565[(uint8_t)s1];
				sq_ptr[3] = (lut_rgb565[(uint8_t)(s1 >> 24)] << 16) | lut_rgb565[(uint8_t)(s1 >> 16)];
				sq_ptr[4] = (lut_rgb565[(uint8_t)(s2 >> 8)] << 16) | lut_rgb565[(uint8_t)s2];
				sq_ptr[5] = (lut_rgb565[(uint8_t)(s2 >> 24)] << 16) | lut_rgb565[(uint8_t)(s2 >> 16)];
				sq_ptr[6] = (lut_rgb565[(uint8_t)(s3 >> 8)] << 16) | lut_rgb565[(uint8_t)s3];
				sq_ptr[7] = (lut_rgb565[(uint8_t)(s3 >> 24)] << 16) | lut_rgb565[(uint8_t)(s3 >> 16)];

				ram_sq_flush_real((void *)block_offset);
				block_offset += 32;
			}

	}
	
	/* Final flush and restoration */
	RAMCAST_BARRIER();
	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
#endif
}
