#ifndef RAMCAST_DREAMCAST_SH4_H
#define RAMCAST_DREAMCAST_SH4_H

#include <stdint.h>

#define RAMCAST_SQ_BASE         0xe0000000
#define RAMCAST_SQ0             0xe0000000
#define RAMCAST_SQ1             0xe0000020
#define RAMCAST_QACR0           (*(volatile uint32_t *)0xff000038)
#define RAMCAST_QACR1           (*(volatile uint32_t *)0xff00003c)
#define RAMCAST_QACR_AREA_RAM   0x0C
#define RAMCAST_SQ_ADDR_MASK    0x03ffffe0

static RAMCAST_INLINE void ram_pref(const void *addr) {
	__builtin_prefetch(addr);
}

static RAMCAST_INLINE void ram_sq_flush(const void *addr) {
	__asm__ __volatile__("pref @%0" : : "r" ((uint32_t)RAMCAST_SQ_BASE | ((uintptr_t)addr & RAMCAST_SQ_ADDR_MASK)) : "memory");
}

#define RAMCAST_COMPILER_BARRIER() __asm__ __volatile__("" ::: "memory")

#define RAMCAST_BARRIER() __asm__ __volatile__("nop" ::: "memory")

#define RAMCAST_P2_MASK            0xA0000000
#define RAMCAST_PHYS_TO_P2(addr)   ((void *)((uintptr_t)(addr) | RAMCAST_P2_MASK))

#endif /* RAMCAST_DREAMCAST_SH4_H */
