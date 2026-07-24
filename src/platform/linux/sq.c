#include <string.h>
#include "sq.h"

void linux_mem_zero_sq(void *dest, size_t size) {
	memset(dest, 0, size);
}

void linux_mem_copy_sq(void *dest, const void *src, size_t size) {
	memcpy(dest, src, size);
}

void linux_mem_set32_sq(void *dest, uint32_t val, size_t count) {
	uint32_t *p = (uint32_t *)dest;
	while (count--) {
		*p++ = val;
	}
}
