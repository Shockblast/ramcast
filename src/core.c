#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <ramcast/ramcast.h>
#include "platform/platform.h"

/* Global Shared State Definitions */
uint8_t *ramcast_pool = NULL;
size_t ramcast_pool_total = 0;
uint8_t *ramcast_current_floor = NULL;
struct ramcast_island_s *ramcast_island_head = NULL;
struct ramcast_island_s *ramcast_island_tail = NULL;
ramcast_block_t *ramcast_fast_head = NULL;
ramcast_block_t *ramcast_alloc_cursor = NULL;
uint8_t *ramcast_managed_heap_end = NULL;

/* Internal Island - separate debug universe */
uint8_t *ramcast_internal_base = NULL;
size_t   ramcast_internal_used = 0;
size_t   ramcast_internal_size = 0;

#ifdef PLATFORM_LINUX
pthread_mutex_t managed_mutex;
#else
int ram_irq_depth = 0;
uint32_t ram_irq_saved_sr = 0;
#endif

int ramcast_dbg_flags = 0;

/* Configuration Globals */
size_t ramcast_stack_margin = RAMCAST_DEFAULT_STACK_MARGIN;

/* Internal Island size in KB (configurable via Makefile -DRAMCAST_INTERNAL_KB,
   default 8; use 512+ for debug-companion sessions, the alloc tracker
   alone needs ~330 KB and disables itself with a warning if it doesn't fit).
   Release needs < 3 KB for the ~29 buffer headers, so 8 KB leaves the
   rest of the audited pool to the game (islands + managed heap). */
#ifndef RAMCAST_INTERNAL_KB
#define RAMCAST_INTERNAL_KB 8
#endif

#define RAMCAST_INTERNAL_SIZE RAMCAST_KB(RAMCAST_INTERNAL_KB)

void *ramcast_internal_alloc(size_t size, size_t align) {
	if (RAMCAST_UNLIKELY(!ramcast_internal_base || ramcast_internal_size == 0))
		return NULL;
	if (align == 0) align = 1;

	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(ramcast_internal_used > ramcast_internal_size)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	uintptr_t ptr = (uintptr_t)ramcast_internal_base + ramcast_internal_used;
	uintptr_t aligned = (ptr + align - 1) & ~(uintptr_t)(align - 1);
	size_t padding = (size_t)(aligned - ptr);

	if (RAMCAST_UNLIKELY(padding > ramcast_internal_size ||
	                     size > ramcast_internal_size - padding)) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	size_t total = padding + size;
	if (RAMCAST_UNLIKELY(ramcast_internal_used > ramcast_internal_size - total)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	ramcast_internal_used += total;
	RAMCAST_UNLOCK();
	return (void *)aligned;
}

void Mem_SetStackSafetyMargin(size_t size) {
	if (ramcast_pool) {
		RAMCAST_LOG("ramcast: Warning - Mem_SetStackSafetyMargin called after initialization. Ignored.\n");
		return;
	}
	ramcast_stack_margin = size;
}

static void init_managed_heap(size_t size) {
	if (ramcast_fast_head) return;

	if (size == 0) size = RAMCAST_DEFAULT_SYSTEM_HEAP_SIZE;

	ramcast_island_t sys = Mem_CreateIsland("System", size, RC_TAG_NONE, ISL_STATIC);
	if (RAMCAST_LIKELY(sys)) {
		sys->strategy = MEM_STRATEGY_MANAGED;

		ramcast_fast_head = (ramcast_block_t *)sys->base;
		ramcast_managed_heap_end = (uint8_t *)ramcast_fast_head + sys->size;
		memset(ramcast_fast_head, 0, sizeof(ramcast_block_t));
		ramcast_fast_head->size = sys->size - sizeof(ramcast_block_t);
		ramcast_fast_head->free = 1;
		ramcast_fast_head->magic = RAMCAST_BLOCK_MAGIC;
		ramcast_fast_head->sentinel = RAMCAST_BLOCK_SENTINEL;
		ramcast_alloc_cursor = ramcast_fast_head;

		RAMCAST_LOG("ramcast: 'System' island (%s) initialized for managed heap.\n",
				   ramcast_format_size(size));
	}
}

RAMCAST_ATTR_COLD void Mem_Init(const MemConfig *config) {
	if (ramcast_pool) return;

	MemConfig defaults = {0};
	if (!config) config = &defaults;

	uintptr_t audit_start;
	size_t audit_size;

	if (config->pool_addr) {
		if (config->pool_size < RAMCAST_KB(64)) {
			RAMCAST_ERROR(1, "Mem_Init: Pool too small (size=%zu)\n", config->pool_size);
			return;
		}
		/* Explicit pools must be 32B-aligned for SQ/cache. Align up the
		 * base and shrink the size accordingly instead of silently
		 * creating misaligned islands. */
		uintptr_t base = (uintptr_t)config->pool_addr;
		uintptr_t aligned = (base + RAMCAST_CACHE_LINE - 1) & ~(uintptr_t)(RAMCAST_CACHE_LINE - 1);
		size_t shrink = aligned - base;
		if (shrink >= config->pool_size) {
			RAMCAST_ERROR(1, "Mem_Init: Aligned pool too small\n");
			return;
		}
		audit_start = aligned;
		audit_size = (config->pool_size - shrink) & ~(size_t)(RAMCAST_CACHE_LINE - 1);
		if (audit_size < RAMCAST_KB(64)) {
			RAMCAST_ERROR(1, "Mem_Init: Aligned pool too small (size=%zu)\n", audit_size);
			return;
		}
	} else {
		/* .stack_margin en config manda; si es 0 se respeta un
		 * Mem_SetStackSafetyMargin() previo, si no el default. */
		if (config->stack_margin)
			ramcast_stack_margin = config->stack_margin;
		size_t margin = ramcast_stack_margin;
		ramcast_audit(&audit_start, &audit_size, margin, config->pool_size);
		if (RAMCAST_UNLIKELY(audit_size == 0)) {
			RAMCAST_ERROR(1, "Mem_Init: Audit failed. No memory available!\n");
			return;
		}
	}

	/* The pool must be a multiple of the cache line so island carving and
	 * the internal-island carve at the top cannot overrun the reservation.
	 * (Linux posix_memalign returns the requested size verbatim.) */
	audit_size &= ~(size_t)(RAMCAST_CACHE_LINE - 1);
	if (RAMCAST_UNLIKELY(audit_size < RAMCAST_KB(64))) {
		RAMCAST_ERROR(1, "Mem_Init: Pool too small after alignment (size=%zu)\n", audit_size);
		return;
	}

	ramcast_pool = (uint8_t *)audit_start;
	ramcast_pool_total = audit_size;
	ramcast_current_floor = ramcast_pool;
	ramcast_island_head = NULL;
	ramcast_island_tail = NULL;
	ramcast_region_init();

	/* Internal Island: carve from the top of the audited pool. A separate
	   platform_mem_reserve() (a second sbrk) fails on Dreamcast because
	   dc_mem_reserve() reserves all remaining memory for the main pool on
	   its first call, leaving nothing (ramcast_internal_base stays NULL and
	   every Mem_BufferCreate* fails). Carving from the pool guarantees the
	   internal universe is always valid on both platforms. */
	if (!ramcast_internal_base) {
		size_t internal_size = RAMCAST_INTERNAL_SIZE;
		/* Never let the internal island consume the whole audited pool:
		 * a small explicit pool with a large -DRAMCAST_INTERNAL_KB would
		 * otherwise leave zero bytes for islands / the managed heap. */
		size_t max_internal = ramcast_pool_total / 2;
		if (internal_size > max_internal)
			internal_size = max_internal;
		internal_size &= ~(size_t)(RAMCAST_CACHE_LINE - 1);

		uintptr_t base = (uintptr_t)ramcast_pool + ramcast_pool_total - internal_size;
		ramcast_internal_base = (uint8_t *)base;
		ramcast_internal_used = 0;
		ramcast_internal_size = internal_size;

		/* Shrink the visible pool so islands created below (managed heap,
		   StaticPool, HunkPool) never overlap the internal universe. */
		ramcast_pool_total -= internal_size;
	}

	RAMCAST_LOG("[RAMCAST] Initializing heap (%u MB)...\n",
		(unsigned int)(ramcast_pool_total / RAMCAST_MB(1)));

#ifdef PLATFORM_LINUX
	platform_mutex_init();
#endif

	/* heap_size == 0 means default (see RAMCAST_DEFAULT_SYSTEM_HEAP_SIZE).
	 * init_managed_heap() applies the default internally and is a no-op
	 * if the heap already exists. */
	init_managed_heap(config->heap_size);

	ramcast_debug_lifecycle_init();
}

/* Ownership queries (snapshot, no lock). Lets embedders route
 * malloc/free wrappers without peeking at ramcast internals. */
int Mem_Owns(const void *ptr) {
	if (!ptr || !ramcast_pool) return 0;
	const uint8_t *p = (const uint8_t *)ptr;
	return p >= ramcast_pool && p < ramcast_pool + ramcast_pool_total;
}

int Mem_IsManaged(const void *ptr) {
	if (!Mem_Owns(ptr) || !ramcast_fast_head || !ramcast_managed_heap_end)
		return 0;
	const uint8_t *p = (const uint8_t *)ptr;
	return p >= (const uint8_t *)ramcast_fast_head &&
	       p < ramcast_managed_heap_end;
}

int Mem_IsIslandPtr(const void *ptr) {
	return Mem_Owns(ptr) && !Mem_IsManaged(ptr);
}

int Mem_IsReady(void) {
	return ramcast_pool != NULL;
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
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	shz_memmove(dest, src, size);
#elif defined(WITH_LIBFASTMEM)
	extern void memmove_fast(void *dest, const void *src, size_t size);
	memmove_fast(dest, src, size);
#else
	memmove(dest, src, size);
#endif
	return dest;
}

void RAMCAST_ATTR_HOT Mem_ZeroSQ(void *dest, size_t size) {
	if (RAMCAST_UNLIKELY(!dest || size == 0)) return;
	platform_mem_zero_sq(dest, size);
}

void * RAMCAST_ATTR_HOT Mem_Set32(void *dest, uint32_t val, size_t count) {
	void *orig = dest;
	if (RAMCAST_UNLIKELY(count == 0)) return orig;
	if (RAMCAST_UNLIKELY(((uintptr_t)dest & 3))) {
		/* SH-4 faults on misaligned word stores (and the SQ path needs
		 * 4B alignment): emit the value as a little-endian byte stream. */
		uint8_t *b = (uint8_t *)dest;
		for (size_t i = 0; i < count; i++) {
			b[0] = (uint8_t)val;
			b[1] = (uint8_t)(val >> 8);
			b[2] = (uint8_t)(val >> 16);
			b[3] = (uint8_t)(val >> 24);
			b += 4;
		}
		return orig;
	}
	size_t aligned_count = count & ~7u;
	if (aligned_count > 0) {
		platform_mem_set32_sq(dest, val, aligned_count);
		dest = (uint32_t *)dest + aligned_count;
		count -= aligned_count;
	}
	uint32_t *p = (uint32_t *)dest;
	while (count--) {
		*p++ = val;
	}
	return orig;
}

void *RAMCAST_ATTR_HOT Mem_Set16(void *dest, uint16_t val, size_t count) {
	void *orig = dest;
	uintptr_t addr = (uintptr_t)dest;

	if (RAMCAST_UNLIKELY(count == 0)) return orig;
	if (RAMCAST_UNLIKELY(addr & 1)) {
		/* Odd address: word stores would fault on SH-4. Byte stream. */
		uint8_t *b = (uint8_t *)dest;
		for (size_t i = 0; i < count; i++) {
			b[0] = (uint8_t)val;
			b[1] = (uint8_t)(val >> 8);
			b += 2;
		}
		return orig;
	}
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
	return orig;
}

void *RAMCAST_ATTR_HOT Mem_Set8(void *dest, uint8_t val, size_t count) {
	return Mem_Set(dest, (int)val, count);
}

void RAMCAST_ATTR_HOT Mem_EraseTag(int tag) {
	if (tag == RC_TAG_NONE) return;

	/* Phase 1 (lock): collect managed blocks + islands with this tag.
	 * Collected managed blocks are marked free == 2 ("erasing") while
	 * unlocked so the allocator, Mem_Free and Mem_Realloc cannot reuse or
	 * coalesce them before the wipe completes.
	 * Phase 2 (no lock): SQ wipe. Wiping MBs with IRQ-off freezes
	 * audio/PVR/scheduler, so never hold RAMCAST_LOCK across ZeroSQ.
	 * Phase 3 (lock): revalidate and release the erasing blocks. */
	void *ptrs[RAMCAST_FREETAG_MAX_BATCH];
	size_t sizes[RAMCAST_FREETAG_MAX_BATCH];
	ramcast_island_t isls[RAMCAST_FREETAG_MAX_BATCH];
	uint32_t isl_epochs[RAMCAST_FREETAG_MAX_BATCH];
	int count = 0, isl_count = 0;
	int isl_truncated = 0;
	int first = 1;

	/* Managed blocks are processed in batches until none remain:
	 * a single batch used to silently skip blocks beyond the cap.
	 * Islands are collected once, on the first pass. */
	for (;;) {
	count = 0;
	RAMCAST_LOCK();
	ramcast_block_t *curr = ramcast_fast_head;
	while (curr && count < RAMCAST_FREETAG_MAX_BATCH) {
		if (curr->free == 0 && curr->tag == tag) {
			ptrs[count] = curr + 1;
			sizes[count] = curr->size;
			curr->free = 2; /* erasing: not allocatable/freeable */
			count++;
		}
		curr = curr->next;
	}
	if (!first) isl_count = 0;
	struct ramcast_island_s *isl = ramcast_island_head;
	while (isl && first && isl_count < RAMCAST_FREETAG_MAX_BATCH) {
		if (isl->tag == tag && isl->magic == RAMCAST_ISLAND_MAGIC) {
			isls[isl_count] = isl;
			isl_epochs[isl_count] = isl->epoch;
			isl_count++;
		}
		isl = isl->next;
	}
	if (first && isl) isl_truncated = 1;
	int truncated = (count >= RAMCAST_FREETAG_MAX_BATCH);
	RAMCAST_UNLOCK();

	for (int i = 0; i < count; i++) {
		size_t wipe_size = sizes[i];
		if ((ramcast_dbg_flags & RAMCAST_DBG_CANARY) && wipe_size >= RAMCAST_CANARY_SIZE)
			wipe_size -= RAMCAST_CANARY_SIZE;
		Mem_ZeroSQ(ptrs[i], wipe_size);
	}
	for (int i = 0; i < isl_count; i++) {
		/* Revalidate generation: the island may have been cleared
		 * (epoch moved) while we were unlocked. */
		if (isls[i]->magic == RAMCAST_ISLAND_MAGIC &&
		    isls[i]->epoch == isl_epochs[i])
			Mem_EraseIsland(isls[i]);
	}

	RAMCAST_LOCK();
	for (int i = 0; i < count; i++) {
		ramcast_block_t *b = (ramcast_block_t *)((uint8_t *)ptrs[i] - sizeof(ramcast_block_t));
		if (!Mem_Owns(b) || !Mem_IsManaged(ptrs[i]))
			continue;
		if (b->magic != RAMCAST_BLOCK_MAGIC || b->free != 2 || b->tag != tag)
			continue;
		if (b->size != sizes[i])
			continue;
		/* Hand the block back to the normal free path (canary verify,
		 * fill-dead, tracking, coalescing). */
		b->free = 0;
		ramcast_free_locked(ptrs[i]);
	}
	RAMCAST_UNLOCK();

	first = 0;
	if (!truncated)
		break;
	/* Batch was full: loop to collect the next batch. If that
	 * scan finds nothing, the next iteration breaks via !truncated. */
	}

	if (isl_truncated)
		RAMCAST_LOG("[RAMCAST WARN] Mem_EraseTag(%d): island batch limit (%d) hit; some islands not erased\n", tag, RAMCAST_FREETAG_MAX_BATCH);
}

void RAMCAST_ATTR_HOT Mem_CopySQ(void *dest, const void *src, size_t size) {
	/* Requires 32B-aligned dest, 8B-aligned src and 32B-multiple size;
	 * anything else falls back to Mem_Copy. On Dreamcast:
	 *  - cacheable system RAM with SH4ZAM uses shz_memcpy32 (benchmarks
	 *    show the cached copy beats SQ on cached RAM);
	 *  - uncached/VRAM/TA destinations use the Store Queue (sh4zam
	 *    shz_sq_memcpy32 under KOS sq_lock when linked, KOS sq_cpy
	 *    otherwise).
	 * On Linux: falls back to memcpy. */
	if (RAMCAST_UNLIKELY(!dest || !src || (size & 31) ||
	                ((uintptr_t)dest & 31) || ((uintptr_t)src & 7))) {
		Mem_Copy(dest, src, size);
		return;
	}
	platform_mem_copy_sq(dest, src, size);
}


