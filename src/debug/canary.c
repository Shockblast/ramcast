#include <stddef.h>
#include <stdint.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

void debug_canary_write(void *data, size_t alloc_size) {
	if (alloc_size < RAMCAST_CANARY_SIZE) return;

	uint32_t *canary = (uint32_t *)((uint8_t *)data + alloc_size - RAMCAST_CANARY_SIZE);
	*canary = RAMCAST_CANARY_VALUE;
}

int debug_canary_check(const void *data, size_t alloc_size) {
	if (alloc_size < RAMCAST_CANARY_SIZE) return 1;
	if (!(ramcast_dbg_flags & RAMCAST_DBG_CANARY)) return 1;

	const uint32_t *canary = (const uint32_t *)((const uint8_t *)data
	                            + alloc_size - RAMCAST_CANARY_SIZE);

	if (*canary == RAMCAST_CANARY_VALUE) return 1;

	debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
	                "CANARY DEAD at %p! Expected 0x%08X, got 0x%08X",
	                data, (unsigned int)RAMCAST_CANARY_VALUE,
	                (unsigned int)*canary);

	return 0;
}

void debug_canary_report_all(void) {
	if (!ramcast_pool || !ramcast_fast_head) {
		debug_log_raw("No managed heap to scan for canaries.\n");
		return;
	}

	int dead = Mem_VerifyCanaries("debug_canary_report_all");
	debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
	                "Canary scan complete: %d dead canary(s) found.", dead);
}

void ramcast_debug_canary_set(void *user_data, size_t alloc_size) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_CANARY)) return;
	debug_canary_write(user_data, alloc_size);
}

int ramcast_debug_canary_verify(const void *user_data, size_t alloc_size) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_CANARY)) return 1;

	if (!debug_canary_check(user_data, alloc_size)) {
		ramcast_debug_panic(__FILE__, __LINE__,
		                    "Heap buffer overflow detected (canary dead).");
		return 0;
	}
	return 1;
}
