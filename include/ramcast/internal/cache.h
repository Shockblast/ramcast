#ifndef RAMCAST_INTERNAL_CACHE_H
#define RAMCAST_INTERNAL_CACHE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define RAMCAST_ATTR_MALLOC          __attribute__((__malloc__))
#define RAMCAST_ATTR_RETURNS_NONNULL __attribute__((returns_nonnull))
#define RAMCAST_ATTR_WARN_UNUSED     __attribute__((warn_unused_result))
#define RAMCAST_INLINE               __always_inline
#define RAMCAST_ATTR_NORETURN        __attribute__((noreturn))
#define RAMCAST_ATTR_HOT             __attribute__((hot))
#define RAMCAST_ATTR_COLD            __attribute__((cold))
#define RAMCAST_ATTR_PURE            __attribute__((pure))
#define RAMCAST_ATTR_CONST           __attribute__((const))
#define RAMCAST_ALIGNAS_SIZE(SIZE)   __attribute__((__aligned__(SIZE)))
#define RAMCAST_ALIGNAS_TYPE(TYPE)   __attribute__((__aligned__(__alignof__(TYPE))))
#define RAMCAST_LIKELY(x)            __builtin_expect(!!(x), 1)
#define RAMCAST_UNLIKELY(x)          __builtin_expect(!!(x), 0)
#define RAMCAST_COMPILER_BARRIER()   __asm__ __volatile__("" ::: "memory")

#if defined(PLATFORM_DREAMCAST)
#  include "../dreamcast/internal/cache.h"
#elif defined(PLATFORM_LINUX)
#  include "../linux/internal/cache.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

#ifndef RAMCAST_IS_ALIGNED
#define RAMCAST_IS_ALIGNED(ptr, align) \
	(((uintptr_t)(ptr) & ((align) - 1)) == 0)
#endif

#ifndef RAMCAST_ALIGN_UP
#define RAMCAST_ALIGN_UP(ptr, align) \
	((void *)(((uintptr_t)(ptr) + ((align) - 1)) & ~((align) - 1)))
#endif

#ifndef RAMCAST_ALIGN_SIZE
#define RAMCAST_ALIGN_SIZE(size, align) \
	(((size) + ((align) - 1)) & ~((align) - 1))
#endif

#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
#  include <sh4zam/shz_mem.h>
#endif

/* Optimized memory operations (platform-aware) */
static RAMCAST_INLINE void ramcast_mem_set_fast(void *dest, int val, size_t size) {
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	if (RAMCAST_LIKELY(val == 0 && !((uintptr_t)dest & 7) && !(size & 7))) {
		shz_memset8(dest, 0, size);
		return;
	}
#endif
	memset(dest, val, size);
}

static RAMCAST_INLINE void ramcast_mem_zero_fast(void *dest, size_t size) {
	ramcast_mem_set_fast(dest, 0, size);
}

static RAMCAST_INLINE void ramcast_mem_copy_fast(void *dest, const void *src, size_t size) {
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	shz_memcpy(dest, src, size);
#else
	memcpy(dest, src, size);
#endif
}

#endif /* RAMCAST_INTERNAL_CACHE_H */
