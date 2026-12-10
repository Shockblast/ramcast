#include <stddef.h>
#include <stdint.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

void ramcast_debug_guard_set(uint32_t *addr, size_t count) {
	(void)addr; (void)count;
}

int debug_guard_log_verify(const uint32_t *addr, size_t count,
                            const char *island, const char *side)
{
	if (!ramcast_check_guards(addr, count)) {
		debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
		                "GUARD CORRUPTED: island '%s' %s side (addr=%p, count=%zu)",
		                island ? island : "?", side ? side : "?",
		                (void *)addr, count);
		return 0;
	}
	return 1;
}

int ramcast_debug_guard_verify(const uint32_t *addr, size_t count,
                               const char *island, const char *side)
{
	return debug_guard_log_verify(addr, count, island, side);
}

/* fill patterns */

void debug_fill_pattern(void *ptr, size_t size, uint8_t byte) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_FILL)) return;
	if (!ptr || size < 4) return;

	uint32_t pattern;
	pattern  = ((uint32_t)byte << 24);
	pattern |= ((uint32_t)byte << 16);
	pattern |= ((uint32_t)byte << 8);
	pattern |=  (uint32_t)byte;

	size_t u32_count = size / 4;
	uint32_t *p = (uint32_t *)ptr;
	for (size_t i = 0; i < u32_count; i++) {
		p[i] = pattern;
	}
}

void ramcast_debug_fill_init(void *ptr, size_t size) {
	debug_fill_pattern(ptr, size, 0xCD);
}

void ramcast_debug_fill_dead(void *ptr, size_t size) {
	debug_fill_pattern(ptr, size, 0xFA);
}
