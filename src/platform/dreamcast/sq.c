#include <ramcast/ramcast.h>
#include <string.h>
#include <dc/memory.h>
#include <dc/sq.h>
#include <kos/cache.h>
#include "sq.h"

/* Cacheable P0/P1/P3 aliases vs uncached P2/P4. Dreamcast system RAM is
 * normally accessed through P1 (0x8c...); VRAM, the TA FIFO and AICA RAM
 * live in P2/P4 and do not need data-cache invalidation. */
static RAMCAST_INLINE int dc_sq_range_is_cached(const void *p) {
	uintptr_t area = (uintptr_t)p & 0xE0000000u;
	return area != 0xA0000000u && area != 0xE0000000u;
}

static RAMCAST_INLINE void dc_sq_inval_if_cached(void *dest, size_t size) {
	if (dc_sq_range_is_cached(dest))
		dcache_inval_range((uintptr_t)dest, size);
}

void dc_mem_zero_sq(void *dest, size_t size) {
	/* Head: bytes needed to reach 32B alignment (0 if already aligned). */
	size_t misalign = (uintptr_t)dest & 31;
	size_t head = misalign ? 32 - misalign : 0;
	if (RAMCAST_UNLIKELY(head)) {
		if (head > size) head = size;
		memset(dest, 0, head);
		dest = (uint8_t *)dest + head;
		size -= head;
	}

	/* Body: largest multiple of 32. KOS sq_clr() handles the QACR/MMU
	 * setup, the SQ0/SQ1 traffic and per-burst refill (and serializes
	 * against KOS PVR/audio SQ users through sq_mutex). */
	size_t tail = size & 31;
	size_t body = size - tail;

	if (RAMCAST_LIKELY(body >= 64)) {
		/* Discard any cached (possibly dirty) lines first: SQ writes
		 * bypass the D-cache, and these full lines are overwritten. */
		dc_sq_inval_if_cached(dest, body);
		sq_clr(dest, body);
		sq_wait();
	} else if (RAMCAST_UNLIKELY(body)) {
		memset(dest, 0, body);
	} else if (tail == 0) {
		return;
	}

	if (body)
		dest = (uint8_t *)dest + body;

	if (RAMCAST_UNLIKELY(tail))
		memset(dest, 0, tail);
}

void dc_mem_copy_sq(void *dest, const void *src, size_t size) {
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	if (dc_sq_range_is_cached(dest)) {
		/* Cached 32-byte copy. SH4ZAM benchmarks show this beats SQ
		 * for cacheable system RAM (the SQ path pays cache
		 * invalidation + mutex overhead). Non-cached targets (VRAM,
		 * TA, etc.) still go through the Store Queue below. */
		shz_memcpy32(dest, src, size);
		return;
	}
	uint32_t *d = sq_lock(dest);
	shz_sq_memcpy32(d, src, size);
	sq_unlock();
	sq_wait();
#else
	/* KOS sq_cpy() handles QACR/MMU, source alignment and the 1 MiB
	 * chunking limit when the MMU's 2 MiB SQ window is active. */
	dc_sq_inval_if_cached(dest, size);
	sq_cpy(dest, src, size);
	sq_wait();
#endif
}

void dc_mem_set32_sq(void *dest, uint32_t val, size_t count) {
	if (RAMCAST_UNLIKELY(count == 0)) return;

	/* Head: uint32_t values needed to reach 32B alignment (0 if aligned). */
	size_t misalign = (uintptr_t)dest & 31;
	size_t head = misalign ? (32 - misalign) >> 2 : 0;
	if (RAMCAST_UNLIKELY(head)) {
		if (head > count) head = count;
		uint32_t *p = (uint32_t *)dest;
		for (size_t i = 0; i < head; i++)
			p[i] = val;
		dest = (uint32_t *)dest + head;
		count -= head;
	}

	if (RAMCAST_UNLIKELY(count == 0)) return;

	/* Tail: values beyond the last SQ block */
	size_t tail = count & 7;
	size_t body = count - tail;

	if (RAMCAST_LIKELY(body >= 16)) {
		size_t bytes = body << 2;
		dc_sq_inval_if_cached(dest, bytes);
		sq_set32(dest, val, bytes);
		sq_wait();
	} else if (RAMCAST_UNLIKELY(body)) {
		uint32_t *p = (uint32_t *)dest;
		for (size_t i = 0; i < body; i++)
			p[i] = val;
	}

	if (body)
		dest = (uint32_t *)dest + body;

	if (RAMCAST_UNLIKELY(tail)) {
		uint32_t *p = (uint32_t *)dest;
		for (size_t i = 0; i < tail; i++)
			p[i] = val;
	}
}
