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