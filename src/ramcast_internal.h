#ifndef RAMCAST_INTERNAL_H
#define RAMCAST_INTERNAL_H

#include <stdint.h>
#include <stddef.h>

#define MEM_FREETAG_MAX_BATCH 512
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ramcast.h>  /* Public Master Header */

#if defined(WITH_SH4ZAM)
#  include <sh4zam/shz_mem.h>
#endif

/* ============================================= */
/* Forward Declarations & Types                  */
/* ============================================= */

#ifndef PLATFORM_PC
#include <arch/arch.h>
#include <dc/sq.h>
/* Interrupt safety via SR.IMASK (not BL bit — BL+exception = manual reset!) */
extern int      ram_irq_depth;
extern uint32_t ram_irq_saved_sr;
#define RAMCAST_LOCK()   do { if (ram_irq_depth++ == 0) ram_irq_saved_sr = ram_irq_disable(); } while(0)
#define RAMCAST_UNLOCK() do { if (--ram_irq_depth == 0) ram_irq_restore(ram_irq_saved_sr); } while(0)
#define MANAGED_LOCK()   RAMCAST_LOCK()
#define MANAGED_UNLOCK() RAMCAST_UNLOCK()
#else
#include <pthread.h>
#include <stdbool.h>
extern pthread_mutex_t managed_mutex;
#define RAMCAST_LOCK() pthread_mutex_lock(&managed_mutex)
#define RAMCAST_UNLOCK() pthread_mutex_unlock(&managed_mutex)
#define MANAGED_LOCK() RAMCAST_LOCK()
#define MANAGED_UNLOCK() RAMCAST_UNLOCK()
#endif

#define MEM_BLOCK_MAGIC    0x4D454D42  /* "MEMB" */
#define MEM_BLOCK_SENTINEL 0xDEADBEEF
#define MEM_ISLAND_MAGIC   0x49534C44  /* "ISLD" */
#define GUARD_PATTERN      0xDEADBEEF

#ifndef MEM_CANARY_ENABLED
#define MEM_CANARY_ENABLED 0
#endif
#define MEM_CANARY_VALUE   0xDEADCAFE
#define MEM_CANARY_SIZE    4

/* Managed Heap Block */
typedef struct mem_block_s {
	size_t size;
	int tag;
	int free;
	uint32_t magic;
	uint32_t sentinel;  /* Guard against small header overwrites */
	struct mem_block_s *prev, *next;
	uint32_t padding[1]; // Pad to 32 bytes
} MEM_ALIGNAS_SIZE(32) mem_block_t;

/* Island Structure */
struct mem_island_s {
	char name[32];
	uint8_t *base;
	size_t size;
	size_t used;
	int tag;
	mem_strategy_t strategy;
	mem_type_t type;
	uint32_t magic;
	struct mem_island_s *fallback; /* If this island is full, try allocating here */
	struct mem_island_s *next;
} MEM_ALIGNAS_SIZE(32);

/* ============================================= */
/* Global Shared State                           */
/* ============================================= */

/* Roots */
extern uint8_t *mem_pool;
extern size_t mem_pool_total;
extern uint8_t *mem_current_floor;
extern struct mem_island_s *island_head;
extern struct mem_island_s *island_tail;
extern mem_block_t *fast_head;
extern uint8_t *managed_heap_end;  /* End of the managed heap region (System island) */
extern int in_mem_check;
extern size_t ramcast_stack_margin;

extern void (*ramcast_print_func)(const char *, ...);
#ifndef RAMCAST_LOG
#define RAMCAST_LOG(...) do { if (ramcast_print_func) ramcast_print_func(__VA_ARGS__); else printf(__VA_ARGS__); } while(0)
#endif

#ifndef RAMCAST_ERROR
#define RAMCAST_ERROR(level, ...) do { RAMCAST_LOG(__VA_ARGS__); if (level == 1) abort(); } while(0)
#endif

/* ============================================= */
/* Guard Pattern Helpers                         */
/* ============================================= */

/* Fast guard pattern write */
static inline void MEM_ATTR_HOT mem_write_guards(uint32_t *dest, size_t count) {
	while (count >= 4) {
		dest[0] = GUARD_PATTERN;
		dest[1] = GUARD_PATTERN;
		dest[2] = GUARD_PATTERN;
		dest[3] = GUARD_PATTERN;
		dest += 4;
		count -= 4;
	}
	while (count--) {
		*dest++ = GUARD_PATTERN;
	}
}

/* Fast guard pattern check */
static inline int MEM_ATTR_HOT mem_check_guards(const uint32_t *src, size_t count) {
	while (count >= 4) {
		if (MEM_UNLIKELY(src[0] != GUARD_PATTERN)) return 0;
		if (MEM_UNLIKELY(src[1] != GUARD_PATTERN)) return 0;
		if (MEM_UNLIKELY(src[2] != GUARD_PATTERN)) return 0;
		if (MEM_UNLIKELY(src[3] != GUARD_PATTERN)) return 0;
		src += 4;
		count -= 4;
	}
	while (count--) {
		if (MEM_UNLIKELY(*src++ != GUARD_PATTERN)) return 0;
	}
	return 1;
}

/* ============================================= */
/* Prefetch & Optimized Opps                     */
/* ============================================= */

#define MEM_PREFETCH_ISLAND(uni) ram_pref(uni)
#define MEM_PREFETCH_ALLOC_TARGET(uni) \
	ram_pref((char *)(uni)->base + (uni)->used)

static inline void MEM_ATTR_HOT mem_set_fast(void *dest, int val, size_t size) {
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	if (MEM_LIKELY(val == 0 && !((uintptr_t)dest & 7) && !(size & 7))) {
		shz_memset8(dest, 0, size);
		return;
	}
#endif
#ifdef WITH_LIBFASTMEM
	extern void memset_fast(void *dest, int val, size_t size);
	memset_fast(dest, val, size);
#else
	memset(dest, val, size);
#endif
}

static inline void MEM_ATTR_HOT mem_zero_fast(void *dest, size_t size) {
	mem_set_fast(dest, 0, size);
}

static inline void MEM_ATTR_HOT mem_copy_fast(void *dest, const void *src, size_t size) {
#if defined(WITH_SH4ZAM)
	shz_memcpy(dest, src, size);
#elif defined(WITH_LIBFASTMEM)
	extern void memcpy_fast(void *dest, const void *src, size_t size);
	memcpy_fast(dest, src, size);
#else
	memcpy(dest, src, size);
#endif
}

/* ============================================= */
/* Alignment Configuration                       */
/* ============================================= */

#ifdef MEM_DEBUG_ALIGNMENT
	#define MEM_ISLAND_ALIGN 8192
#else
	#define MEM_ISLAND_ALIGN 32
#endif

#define MEM_ALLOC_ALIGN 8
#define ISLAND_GUARD_SIZE 32

/* ============================================= */
/* Internal Diagnostic Protoypes                 */
/* ============================================= */

void Mem_Check(const char *label);

#if MEM_CANARY_ENABLED
int Mem_VerifyCanaries(const char *label);
#endif

const char *mem_format_size(size_t bytes);
float mem_percentage(size_t part, size_t total);

/* Internal Allocators (No locking) */
bool mem_free_locked(void *ptr);

/* Island Internal Lookup */
struct mem_island_s *find_island_by_tag(int tag);

#endif /* RAMCAST_INTERNAL_H */
