#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <ramcast/ramcast.h>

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
	printf("T10: Mem_Set32 offset=1 size=256 val=0xDEADBEEF...\n");
	uint8_t raw[256 + 64];
	fill_pattern(raw, sizeof(raw), 0x00);
	uint32_t *buf = (uint32_t *)(raw + 1);
	Mem_Set32(buf, 0xDEADBEEF, 64);
	for (int i = 0; i < 64; i++)
		CHECK(buf[i] == 0xDEADBEEF, "value mismatch");
}

static void test_T11(void) {
	printf("T11: Mem_Set32 offset=2 size=16 val=0xCAFE...\n");
	uint8_t raw[16 + 64];
	fill_pattern(raw, sizeof(raw), 0x00);
	uint32_t *buf = (uint32_t *)(raw + 2);
	Mem_Set32(buf, 0xCAFE, 4);
	for (int i = 0; i < 4; i++)
		CHECK(buf[i] == 0xCAFE, "value mismatch");
}

static void test_T12(void) {
	printf("T12: Mem_Set16 offset=3 size=16 val=0xBEEF...\n");
	uint8_t raw[16 + 64];
	fill_pattern(raw, sizeof(raw), 0x00);
	uint16_t *buf = (uint16_t *)(raw + 3);
	Mem_Set16(buf, 0xBEEF, 8);
	for (int i = 0; i < 8; i++)
		CHECK(buf[i] == 0xBEEF, "value mismatch");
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
	while(1);
	return failures ? 1 : 0;
}
