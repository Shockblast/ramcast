#ifndef RAMCAST_DREAMCAST_IO_H
#define RAMCAST_DREAMCAST_IO_H

#include <stddef.h>
#include <stdint.h>

#define RAMCAST_PRINTF(...) dbgio_printf(__VA_ARGS__)

static RAMCAST_INLINE void ram_cache_inval(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;
	while (count--) {
		__asm__ __volatile__("ocbi @%0" : : "r" (addr) : "memory");
		addr += 32;
	}
}

static RAMCAST_INLINE void ram_cache_wback_inval(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;
	while (count--) {
		__asm__ __volatile__("ocbp @%0" : : "r" (addr) : "memory");
		addr += 32;
	}
}

static RAMCAST_INLINE void ram_cache_wback(void *start, size_t size) {
	uint32_t addr = (uint32_t)start & ~31;
	size_t count = (size + 31) >> 5;
	while (count--) {
		__asm__ __volatile__("ocbwb @%0" : : "r" (addr) : "memory");
		addr += 32;
	}
}

#endif /* RAMCAST_DREAMCAST_IO_H */
