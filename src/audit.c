#include <ramcast/ramcast.h>
#include "platform/platform.h"

RAMCAST_ATTR_COLD void ramcast_audit(uintptr_t *start, size_t *size, size_t stack_margin, size_t requested_size) {
	(void)stack_margin;
	platform_mem_reserve(start, size, requested_size);
}