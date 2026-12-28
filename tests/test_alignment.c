#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

/* Alignment test for SH-4 cache line efficiency */
void test_alignment() {
	printf("Testing SH-4 32-byte alignment...\n");
	
	/* Test managed heap alignment */
	for (int i = 1; i < 256; i++) {
		void *ptr = Mem_Alloc(i);
		assert(ptr != NULL);
		if (((uintptr_t)ptr % 32) != 0) {
			printf("  FAILED: Pointer %p (size %d) is NOT 32-byte aligned!\n", ptr, i);
			assert(0);
		}
		Mem_Free(ptr);
	}
	printf("  ✓ Managed heap alignment OK\n");

	/* Test island allocation alignment */
	ramcast_island_t island = Mem_CreateIsland("AlignTest", 10 * 1024, 100, RAMCAST_ISL_STATIC);
	for (int i = 1; i < 128; i++) {
		void *ptr = Mem_IslandAlloc(island, i);
		assert(ptr != NULL);
		if (((uintptr_t)ptr % 32) != 0) {
			printf("  FAILED: Island pointer %p (size %d) is NOT 32-byte aligned!\n", ptr, i);
			assert(0);
		}
	}
	printf("  ✓ Island allocation alignment OK\n");
	
	/* Test island header alignment */
	ramcast_island_t i2 = Mem_CreateIsland("AlignSeq", 1024, 101, RAMCAST_ISL_STATIC);
	if (((uintptr_t)i2 % 32) != 0) {
		printf("  FAILED: Island header %p is NOT 32-byte aligned!\n", (void *)i2);
		assert(0);
	}
	printf("  ✓ Island header alignment OK\n");
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_KB(512) }); /* Enough for alignment tests */
	printf("========== ramcast Alignment Tests ==========\n");
	test_alignment();
	printf("============================================\n");
	printf("ALIGNMENT VERIFIED FOR SH-4!\n");
	printf("\nTest complete.\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_alignment");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
