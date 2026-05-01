#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <ramcast.h>
#include "../src/ramcast_internal.h"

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
	mem_island_t island = Mem_CreateIsland("AlignTest", 10 * 1024, 100, ISL_STATIC);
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
	mem_island_t i2 = Mem_CreateSequentialIsland("AlignSeq", 1024, 101, ISL_STATIC);
	if (((uintptr_t)i2 % 32) != 0) {
		printf("  FAILED: Island header %p is NOT 32-byte aligned!\n", (void *)i2);
		assert(0);
	}
	printf("  ✓ Island header alignment OK\n");
}

int main() {
	Mem_Init(0);
	Mem_InitManagedHeap(512 * 1024); /* Enough for alignment tests */
	printf("========== ramcast Alignment Tests ==========\n");
	test_alignment();
	printf("============================================\n");
	printf("ALIGNMENT VERIFIED FOR SH-4!\n");
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
