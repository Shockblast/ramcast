#ifndef RAMCAST_SH4_H
#define RAMCAST_SH4_H

#include <stdint.h>

/* Compiler attributes for optimization */
#define MEM_ATTR_MALLOC         __attribute__((__malloc__))
#define MEM_ATTR_RETURNS_NONNULL __attribute__((returns_nonnull))
#define MEM_ATTR_WARN_UNUSED    __attribute__((warn_unused_result))
#define MEM_ATTR_INLINE         __always_inline
#define MEM_ATTR_NORETURN       __attribute__((noreturn))
#define MEM_ATTR_HOT            __attribute__((hot))
#define MEM_ATTR_COLD           __attribute__((cold))
#define MEM_ATTR_PURE           __attribute__((pure))
#define MEM_ATTR_CONST          __attribute__((const))

/* Alignment attributes */
#define MEM_ALIGNAS_SIZE(SIZE)  __attribute__((__aligned__(SIZE)))
#define MEM_ALIGNAS_TYPE(TYPE)  __attribute__((__aligned__(__alignof__(TYPE))))

/* Branch prediction hints */
#define MEM_LIKELY(x)   __builtin_expect(!!(x), 1)
#define MEM_UNLIKELY(x) __builtin_expect(!!(x), 0)

/* SH-4 hardware intrinsics */
#define SH4_SQ_BASE         0xe0000000
#define SH4_SQ0             0xe0000000
#define SH4_SQ1             0xe0000020
#define SH4_QACR0           (*(volatile uint32_t *)0xff000038)
#define SH4_QACR1           (*(volatile uint32_t *)0xff00003c)

/* QACR Area mapping: 0x0C maps SQ to Area 3 (Main RAM at physical 0x0c000000) */
#define SH4_QACR_AREA_RAM   0x0C

/* Store Queue Address Mask: Bits [25:5] are used to map to the SQ area */
#define SH4_SQ_ADDR_MASK    0x03ffffe0

/**
 * Prefetch data into cache.
 * Uses GCC __builtin_prefetch which avoids the SH-4 literal pool
 * misplacement bug that can occur with raw `pref` inline asm in loops.
 * On non-SH4 targets this is a no-op.
 */
static MEM_ATTR_INLINE void ram_pref(const void *addr) {
	__builtin_prefetch(addr);
}

/**
 * Flush a Store Queue to memory.
 * addr must be the destination address in RAM.
 *
 * NOTE: For internal loop usage, prefer ram_sq_flush_real() from src/sh4/core.S
 * to avoid the GCC SH-4 literal pool misplacement bug.
 */
#ifndef PLATFORM_PC
static MEM_ATTR_INLINE void ram_sq_flush(const void *addr) {
	__asm__ __volatile__("pref @%0" : : "r" ((uint32_t)SH4_SQ_BASE | ((uintptr_t)addr & SH4_SQ_ADDR_MASK)) : "memory");
}
#else
static MEM_ATTR_INLINE void ram_sq_flush(const void *addr) { (void)addr; }
#endif

/**
 * Invalidate a range of the operand cache.
 * Forces the CPU to re-read data from RAM on next access.
 *
 * WARNING: If any cache lines in this range contain dirty (unwritten) data,
 * it WILL BE LOST. For safe invalidation of potentially-dirty cache lines,
 * use ram_cache_wback_inval() instead.
 */
#ifndef PLATFORM_PC
static MEM_ATTR_INLINE void ram_cache_inval(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;

	while (count--) {
		__asm__ __volatile__("ocbi @%0" : : "r" (addr));
		addr += 32;
	}
}
#else
static MEM_ATTR_INLINE void ram_cache_inval(void *start, size_t size) { (void)start; (void)size; }
#endif

/**
 * Write-back and invalidate a range of the operand cache.
 * Flushes dirty cache lines to RAM, then invalidates them.
 * Use before DMA reads to ensure data written by CPU is visible to the bus master.
 */
#ifndef PLATFORM_PC
static MEM_ATTR_INLINE void ram_cache_wback_inval(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;

	while (count--) {
		__asm__ __volatile__("ocbp @%0" : : "r" (addr));
		addr += 32;
	}
}
#else
static MEM_ATTR_INLINE void ram_cache_wback_inval(void *start, size_t size) { (void)start; (void)size; }
#endif

/**
 * Write-back a range of the operand cache without invalidating.
 * Flushes dirty cache lines to RAM but retains them in cache.
 * Use for synchronization where the cache line should remain hot.
 */
#ifndef PLATFORM_PC
static MEM_ATTR_INLINE void ram_cache_wback(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;

	while (count--) {
		__asm__ __volatile__("ocbwb @%0" : : "r" (addr));
		addr += 32;
	}
}
#else
static MEM_ATTR_INLINE void ram_cache_wback(void *start, size_t size) { (void)start; (void)size; }
#endif

/* Memory barriers */
#define MEM_COMPILER_BARRIER() __asm__ __volatile__("" ::: "memory")

/*
 * SH-4 compatible memory barrier — does NOT use `synco` because
 * that instruction only exists on SH-4A, not on the SH7750 in Dreamcast.
 * An uncached P2 read drains the write buffer.
 */
#ifndef PLATFORM_PC
#define MEM_BARRIER()           __asm__ __volatile__("nop" ::: "memory")
#else
#define MEM_BARRIER()           MEM_COMPILER_BARRIER()
#endif

/* IRQ disable/restore for interrupt safety (DC only) */
/* Sets IMASK=0xF (all maskable IRQs blocked), does NOT set BL bit */
#ifndef PLATFORM_PC
static MEM_ATTR_INLINE uint32_t ram_irq_disable(void) {
	uint32_t sr;
	__asm__ __volatile__("stc sr, %0" : "=r" (sr));
	__asm__ __volatile__("ldc %0, sr" : : "r" (sr | 0xF0) : "memory");
	return sr;
}
static MEM_ATTR_INLINE void ram_irq_restore(uint32_t sr) {
	__asm__ __volatile__("ldc %0, sr" : : "r" (sr) : "memory");
}
#endif

/* Physical to P2 (Uncached) mapping: Adds 0xA0000000 to the physical address */
#define MEM_P2_MASK            0xA0000000
#define MEM_PHYS_TO_P2(addr)   ((void *)((uintptr_t)(addr) | MEM_P2_MASK))

/* Alignment helpers */
#define SH4_CACHE_LINE 32

#ifndef MEM_ALIGN_32
#define MEM_ALIGN_32(x) (((x) + (SH4_CACHE_LINE - 1)) & ~(SH4_CACHE_LINE - 1))
#endif

#define MEM_IS_ALIGNED(ptr, align) \
	(((uintptr_t)(ptr) & ((align) - 1)) == 0)

#define MEM_ALIGN_UP(ptr, align) \
	((void *)(((uintptr_t)(ptr) + ((align) - 1)) & ~((align) - 1)))

#define MEM_ALIGN_SIZE(size, align) \
	(((size) + ((align) - 1)) & ~((align) - 1))

#endif /* RAMCAST_SH4_H */
