#include <ramcast/ramcast.h>
#include "sq.h"

extern void ram_sq_flush_real(const void *addr);

void dc_mem_zero_sq(void *dest, size_t size) {
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
	RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
	size_t count = size >> 5;

	d[0] = d[1] = d[2] = d[3] = 0;
	d[4] = d[5] = d[6] = d[7] = 0;

	uint8_t *ptr = (uint8_t *)dest;
	while (count--) {
		ram_sq_flush_real(ptr);
		ptr += 32;
	}

	RAMCAST_BARRIER();
	ram_cache_inval(dest, size);
	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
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
	size_t size = count << 2;
	uint32_t old_qacr0 = RAMCAST_QACR0;
	uint32_t old_qacr1 = RAMCAST_QACR1;

	RAMCAST_QACR0 = RAMCAST_QACR_AREA_RAM;
	RAMCAST_QACR1 = RAMCAST_QACR_AREA_RAM;

	volatile uint32_t *d = (volatile uint32_t *)RAMCAST_SQ0;
	size_t sq_count = size >> 5;

	d[0] = d[1] = d[2] = d[3] = val;
	d[4] = d[5] = d[6] = d[7] = val;

	void *sq_start = dest;
	uint8_t *ptr = (uint8_t *)dest;
	while (sq_count--) {
		ram_sq_flush_real(ptr);
		ptr += 32;
	}

	RAMCAST_BARRIER();
	ram_cache_inval(sq_start, (size_t)(ptr - (uint8_t *)sq_start));
	RAMCAST_QACR0 = old_qacr0;
	RAMCAST_QACR1 = old_qacr1;
}
