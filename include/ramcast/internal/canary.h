#ifndef RAMCAST_INTERNAL_CANARY_H
#define RAMCAST_INTERNAL_CANARY_H

#include <stdint.h>

#define RAMCAST_GUARD_PATTERN 0xDEADBEEF

#ifndef RAMCAST_CANARY_ENABLED
#define RAMCAST_CANARY_ENABLED 0
#endif
#define RAMCAST_CANARY_VALUE   0xDEADCAFE
#define RAMCAST_CANARY_SIZE    4

static RAMCAST_INLINE void ramcast_write_guards(uint32_t *dest, size_t count) {
	while (count >= 4) {
		dest[0] = RAMCAST_GUARD_PATTERN;
		dest[1] = RAMCAST_GUARD_PATTERN;
		dest[2] = RAMCAST_GUARD_PATTERN;
		dest[3] = RAMCAST_GUARD_PATTERN;
		dest += 4;
		count -= 4;
	}
	while (count--)
		*dest++ = RAMCAST_GUARD_PATTERN;
}

static RAMCAST_INLINE int ramcast_check_guards(const uint32_t *src, size_t count) {
	while (count >= 4) {
		if (RAMCAST_UNLIKELY(src[0] != RAMCAST_GUARD_PATTERN)) return 0;
		if (RAMCAST_UNLIKELY(src[1] != RAMCAST_GUARD_PATTERN)) return 0;
		if (RAMCAST_UNLIKELY(src[2] != RAMCAST_GUARD_PATTERN)) return 0;
		if (RAMCAST_UNLIKELY(src[3] != RAMCAST_GUARD_PATTERN)) return 0;
		src += 4;
		count -= 4;
	}
	while (count--)
		if (RAMCAST_UNLIKELY(*src++ != RAMCAST_GUARD_PATTERN)) return 0;
	return 1;
}

#endif /* RAMCAST_INTERNAL_CANARY_H */
