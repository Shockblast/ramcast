#ifndef RAMCAST_LINUX_CACHE_H
#define RAMCAST_LINUX_CACHE_H

#include <stdint.h>

#define RAMCAST_CACHE_LINE 32
#define RAMCAST_RAM_BASE   0

#define RAMCAST_ALIGN_32(x) (((x) + 31) & ~31)

#define RAMCAST_ISLAND_ALIGN     32
#define RAMCAST_ALLOC_ALIGN      8
#define RAMCAST_ISLAND_GUARD_SIZE 32

#define RAMCAST_STACK_MARGIN  (32 * 1024)
#define RAMCAST_DEFAULT_STACK_MARGIN (32 * 1024)

static RAMCAST_INLINE void ram_pref(const void *addr) {
	__builtin_prefetch(addr);
}

#endif /* RAMCAST_LINUX_CACHE_H */
