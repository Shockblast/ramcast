#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

static int failures = 0;

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		printf("  FAIL: %s\n", msg); \
		failures++; \
	} \
} while(0)

static void fill_pattern(void *buf, size_t size, uint8_t byte) {
	memset(buf, byte, size);
}

static int check_zero(const void *buf, size_t size) {
	const uint8_t *p = (const uint8_t *)buf;
	for (size_t i = 0; i < size; i++)
		if (p[i] != 0) return 0;
	return 1;
}

/* NOTE (SH-4): misaligned *word* loads/stores fault in hardware, so the
 * tests below never dereference misaligned uint32_t/uint16_t pointers.
 * Misaligned destinations are verified byte-wise against the expected
 * little-endian value stream (what the byte fallback must emit). */
static int check_u32_stream(const uint8_t *p, uint32_t val, size_t count) {
	const uint8_t *v = (const uint8_t *)&val;
	for (size_t i = 0; i < count * 4; i++)
		if (p[i] != v[i & 3]) return 0;
	return 1;
}

static int check_u16_stream(const uint8_t *p, uint16_t val, size_t count) {
	const uint8_t *v = (const uint8_t *)&val;
	for (size_t i = 0; i < count * 2; i++)
		if (p[i] != v[i & 1]) return 0;
	return 1;
}

static void test_T1(void) {
	printf("T1: Mem_ZeroSQ offset=0 size=32 (regression)...\n");
	uint8_t buf[64];
	fill_pattern(buf, 64, 0xAA);
	Mem_ZeroSQ(buf, 32);
	CHECK(check_zero(buf, 32), "first 32 bytes not zero");
	CHECK(buf[32] == 0xAA, "wrote past boundary");
}

static void test_T2(void) {
	printf("T2: Mem_ZeroSQ offset=1 size=1024...\n");
	uint8_t buf[1024 + 64];
	fill_pattern(buf, sizeof(buf), 0xBB);
	Mem_ZeroSQ(buf + 1, 1024);
	CHECK(check_zero(buf + 1, 1024), "content not zero");
	CHECK(buf[0] == 0xBB, "wrote before start");
	CHECK(buf[1025] == 0xBB, "wrote past end");
}

static void test_T3(void) {
	printf("T3: Mem_ZeroSQ offset=16 size=1024...\n");
	uint8_t buf[1024 + 64];
	fill_pattern(buf, sizeof(buf), 0xCC);
	Mem_ZeroSQ(buf + 16, 1024);
	CHECK(check_zero(buf + 16, 1024), "content not zero");
}

static void test_T4(void) {
	printf("T4: Mem_ZeroSQ offset=31 size=1024...\n");
	uint8_t buf[1024 + 64];
	fill_pattern(buf, sizeof(buf), 0xDD);
	Mem_ZeroSQ(buf + 31, 1024);
	CHECK(check_zero(buf + 31, 1024), "content not zero");
}

static void test_T5(void) {
	printf("T5: Mem_ZeroSQ offset=5 size=17 (no SQ, tiny)...\n");
	uint8_t buf[64];
	fill_pattern(buf, sizeof(buf), 0xEE);
	Mem_ZeroSQ(buf + 5, 17);
	CHECK(check_zero(buf + 5, 17), "content not zero");
}

static void test_T6(void) {
	printf("T6: Mem_ZeroSQ offset=0 size=31 (no SQ, <32)...\n");
	uint8_t buf[64];
	fill_pattern(buf, sizeof(buf), 0xFF);
	Mem_ZeroSQ(buf, 31);
	CHECK(check_zero(buf, 31), "content not zero");
	CHECK(buf[31] == 0xFF, "wrote past boundary");
}

static void test_T7(void) {
	printf("T7: Mem_ZeroSQ offset=1 size=32*N+r for r=0..31...\n");
	for (int r = 0; r < 32; r++) {
		size_t size = 32 * 4 + r;
		uint8_t *buf = (uint8_t *)Mem_Alloc(size + 64);
		fill_pattern(buf, size + 64, 0x11);
		Mem_ZeroSQ(buf + 1, size);
		CHECK(check_zero(buf + 1, size), "content not zero");
		Mem_Free(buf);
	}
}

static void test_T10(void) {
	printf("T10: Mem_Set32 count=65 (SQ + tail) + misaligned dest...\n");
	/* Aligned dest, odd count: 64 via SQ path, 1 via tail. Verifiable
	 * with word reads (aligned, HW-safe). */
	uint32_t abuf[65];
	printf("  abuf=%p align=%lu\n", (void*)abuf,
	       (unsigned long)((uintptr_t)abuf & 31));
	uint32_t *r32 = Mem_Set32(abuf, 0xDEADBEEF, 65);
	CHECK(r32 == abuf, "Mem_Set32 returned advanced pointer instead of dest");
	{
		int shown = 0;
		for (int i = 0; i < 65; i++) {
			if (abuf[i] != 0xDEADBEEF) {
				failures++;
				if (shown < 8) {
					printf("  FAIL: i=%d got=0x%08x\n",
					       i, (unsigned int)abuf[i]);
					shown++;
				}
			}
		}
		if (failures && shown)
			printf("  (...+%d more)\n", failures - shown);
	}
	/* Misaligned dest: byte fallback. Verify byte-wise (a misaligned
	 * word read would fault on SH-4). */
	uint8_t raw[64 + 8];
	fill_pattern(raw, sizeof(raw), 0x00);
	CHECK(Mem_Set32(raw + 1, 0xDEADBEEF, 4) == raw + 1,
	      "misaligned Mem_Set32 return value mismatch");
	CHECK(check_u32_stream(raw + 1, 0xDEADBEEF, 4), "byte stream mismatch");
	CHECK(raw[0] == 0x00, "wrote before start");
	CHECK(raw[1 + 16] == 0x00, "wrote past end");
	/* Same 65-value fill on a managed-heap buffer: isolates stack vs
	 * heap (cache/TLB behavior may differ). */
	{
		uint32_t *hbuf = (uint32_t *)Mem_Alloc(65 * 4);
		if (hbuf) {
			printf("  hbuf=%p align=%lu\n", (void*)hbuf,
			       (unsigned long)((uintptr_t)hbuf & 31));
			Mem_Set32(hbuf, 0xDEADBEEF, 65);
			int hshown = 0, hfails = 0;
			for (int i = 0; i < 65; i++) {
				if (hbuf[i] != 0xDEADBEEF) {
					hfails++;
					if (hshown < 8) {
						printf("  HFAIL: i=%d got=0x%08x\n",
						       i, (unsigned int)hbuf[i]);
						hshown++;
					}
				}
			}
			if (hfails)
				printf("  heap: %d/65 wrong\n", hfails);
			else
				printf("  heap: 65/65 ok\n");
#ifdef PLATFORM_DREAMCAST
			/* P2 (uncached alias) readback: if P2 shows val while P1
			 * shows 0, the SQ landed in RAM and P1 is reading stale
			 * cache (OCBI problem). If P2 also shows 0, the SQ never
			 * landed (flush/QACR problem). */
			{
				volatile uint32_t *p2 =
					(volatile uint32_t *)((uintptr_t)hbuf | 0x20000000u);
				tprintf("  P2: [0]=0x%08x [5]=0x%08x [32]=0x%08x\n",
					(unsigned int)p2[0], (unsigned int)p2[5],
					(unsigned int)p2[32]);
			}
#endif
			failures += hfails ? 1 : 0;
			Mem_Free(hbuf);
		}
	}
}

static void test_T11(void) {
	printf("T11: Mem_Set32 count=13 (scalar body + tail), aligned...\n");
	uint32_t abuf[13];
	Mem_Set32(abuf, 0xCAFE, 13);
	for (int i = 0; i < 13; i++)
		CHECK(abuf[i] == 0xCAFE, "value mismatch");
}

static void test_T12(void) {
	printf("T12: Mem_Set16 count=7 (packed + remainder) + odd dest...\n");
	uint16_t abuf[7];
	uint16_t *r16 = Mem_Set16(abuf, 0xBEEF, 7);
	for (int i = 0; i < 7; i++)
		CHECK(abuf[i] == 0xBEEF, "value mismatch");
	CHECK(r16 == abuf, "Mem_Set16 returned advanced pointer instead of dest");
	/* Odd dest: byte fallback, verified byte-wise. */
	uint8_t raw[16 + 8];
	fill_pattern(raw, sizeof(raw), 0x00);
	CHECK(Mem_Set16(raw + 3, 0xBEEF, 4) == raw + 3,
	      "odd-dest Mem_Set16 return value mismatch");
	CHECK(check_u16_stream(raw + 3, 0xBEEF, 4), "byte stream mismatch");
	CHECK(raw[2] == 0x00, "wrote before start");
	CHECK(raw[3 + 8] == 0x00, "wrote past end");
}

static void test_T13(void) {
	printf("T13: Mem_ZeroSQ offset=1 size=1MB, check pattern preserved...\n");
	size_t size = 1024 * 1024;
	uint8_t *buf = (uint8_t *)Mem_Alloc(size + 64);
	fill_pattern(buf, size + 64, 0xAA);
	Mem_ZeroSQ(buf + 1, size);
	CHECK(check_zero(buf + 1, size), "1MB not zeroed");
	CHECK(buf[0] == 0xAA, "byte before region modified");
	CHECK(buf[size + 1] == 0xAA, "byte after region modified");
	Mem_Free(buf);
}

int main(void) {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(2) });

	printf("========== SQ Unaligned Tests ==========\n");

	test_T1();
	test_T2();
	test_T3();
	test_T4();
	test_T5();
	test_T6();
	test_T7();
	test_T10();
	test_T11();
	test_T12();
	test_T13();

	printf("========================================\n");
	if (failures == 0)
		printf("ALL SQ UNALIGNED TESTS PASSED!\n");
	else
		printf("%d TEST(S) FAILED!\n", failures);

	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(failures == 0, "test_sq_unaligned");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return failures ? 1 : 0;
#else
	while(1);
#endif
	return failures ? 1 : 0;
}
