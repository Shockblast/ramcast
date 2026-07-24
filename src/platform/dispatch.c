#include <stddef.h>
#include <stdint.h>

#include "platform.h"

void platform_mem_reserve(uintptr_t *start, size_t *size, size_t requested) {
#if defined(PLATFORM_DREAMCAST)
	dc_mem_reserve(start, size, requested);
#elif defined(PLATFORM_LINUX)
	linux_mem_reserve(start, size, requested);
#endif
}

void platform_dump_map(void) {
#if defined(PLATFORM_DREAMCAST)
	dc_dump_map();
#elif defined(PLATFORM_LINUX)
	linux_dump_map();
#endif
}

void platform_mutex_init(void) {
#if defined(PLATFORM_LINUX)
	linux_mutex_init();
#endif
	/* Dreamcast: no-op, mutex init is inline in ramcast_audit via IRQ locks */
}

void platform_mem_zero_sq(void *dest, size_t size) {
#if defined(PLATFORM_DREAMCAST)
	dc_mem_zero_sq(dest, size);
#elif defined(PLATFORM_LINUX)
	linux_mem_zero_sq(dest, size);
#endif
}

void platform_mem_copy_sq(void *dest, const void *src, size_t size) {
#if defined(PLATFORM_DREAMCAST)
	dc_mem_copy_sq(dest, src, size);
#elif defined(PLATFORM_LINUX)
	linux_mem_copy_sq(dest, src, size);
#endif
}

void platform_mem_set32_sq(void *dest, uint32_t val, size_t count) {
#if defined(PLATFORM_DREAMCAST)
	dc_mem_set32_sq(dest, val, count);
#elif defined(PLATFORM_LINUX)
	linux_mem_set32_sq(dest, val, count);
#endif
}