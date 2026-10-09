#include <ramcast/ramcast.h>
#include "sq.h"

extern void ram_sq_flush_real(const void *addr);

void dc_mem_zero_sq(void *dest, size_t size) {
	/* Head: bytes needed to reach 32B alignment (0 if already aligned).
	 * The SQ burst below requires a 32B-aligned address; using the raw
	 * misalignment as the count leaves dest unaligned and hangs/crashes. */
	size_t misalign = (uintptr_t)dest & 31;
	size_t head = misalign ? 32 - misalign : 0;
	if (RAMCAST_UNLIKELY(head)) {
		if (head > size) head = size;
		memset(dest, 0, head);
		dest = (uint8_t *)dest + head;
		size -= head;
	}

	/* Body: largest multiple of 32 */
	size_t tail = size & 31;
	size_t body = size - tail;

	if (RAMCAST_LIKELY(body >= 64)) {
		uint32_t old_qacr0 = RAMCAST_QACR0;
		uint32_t old_qacr1 = RAMCAST_QACR1;

		RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
		RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

		volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
		size_t count = body >> 5;

		d[0] = d[1] = d[2] = d[3] = 0;
		d[4] = d[5] = d[6] = d[7] = 0;

		uint8_t *ptr = (uint8_t *)dest;
		while (count--) {
			ram_sq_flush_real(ptr);
			ptr += 32;
		}

		RAMCAST_BARRIER();
		ram_cache_inval(dest, body);
		RAMCAST_QACR0 = old_qacr0;
		RAMCAST_QACR1 = old_qacr1;

		dest = (uint8_t *)dest + body;
	} else if (RAMCAST_UNLIKELY(body)) {
		memset(dest, 0, body);
		dest = (uint8_t *)dest + body;
	}

	if (RAMCAST_UNLIKELY(tail))
		memset(dest, 0, tail);
}

void dc_mem_copy_sq(void *dest, const void *src, size_t size) {
#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
	shz_memcpy32(dest, src, size);
#else
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
	RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
	const uint32_t *s = (const uint32_t *)src;
	size_t count = size >> 5;

	uint8_t *ptr = (uint8_t *)dest;
	while (count--) {
		uint32_t r0 = s[0]; uint32_t r1 = s[1]; uint32_t r2 = s[2]; uint32_t r3 = s[3];
		uint32_t r4 = s[4]; uint32_t r5 = s[5]; uint32_t r6 = s[6]; uint32_t r7 = s[7];

		d[0] = r0; d[1] = r1; d[2] = r2; d[3] = r3;
		d[4] = r4; d[5] = r5; d[6] = r6; d[7] = r7;

		ram_sq_flush_real(ptr);
		ptr += 32;
		s += 8;
	}

	RAMCAST_BARRIER();
	ram_cache_inval(dest, size);
	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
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
		size_t size = body << 2;
		uint32_t old_qacr0 = RAMCAST_QACR0;
		uint32_t old_qacr1 = RAMCAST_QACR1;

		RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
		RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

		volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
		size_t sq_count = size >> 5;

		void *sq_start = dest;
		uint8_t *ptr = (uint8_t *)dest;
		while (sq_count--) {
			/* Refill per burst (same pattern as dc_mem_copy_sq): the
			 * queue contents must be valid at every PREF, not just
			 * the first one. */
			d[0] = d[1] = d[2] = d[3] = val;
			d[4] = d[5] = d[6] = d[7] = val;
			ram_sq_flush_real(ptr);
			ptr += 32;
		}

		RAMCAST_BARRIER();
		ram_cache_inval(sq_start, (size_t)(ptr - (uint8_t *)sq_start));
		RAMCAST_QACR0 = old_qacr0;
		RAMCAST_QACR1 = old_qacr1;

		dest = (uint32_t *)ptr;
	} else if (RAMCAST_UNLIKELY(body)) {
		uint32_t *p = (uint32_t *)dest;
		for (size_t i = 0; i < body; i++)
			p[i] = val;
		dest = (uint32_t *)dest + body;
	}

	if (RAMCAST_UNLIKELY(tail)) {
		uint32_t *p = (uint32_t *)dest;
		for (size_t i = 0; i < tail; i++)
			p[i] = val;
	}
}
