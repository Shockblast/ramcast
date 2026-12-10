#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

#define STRESS_ITERATIONS 1000
#define MAX_POINTERS 100

void test_managed_stress() {
	printf("Testing Managed Heap Stress & Fragmentation...\n");
	
	void *ptrs[MAX_POINTERS] = {0};
	int sizes[MAX_POINTERS] = {0};
	
	for (int i = 0; i < STRESS_ITERATIONS; i++) {
		int slot = rand() % MAX_POINTERS;
		
		if (ptrs[slot]) {
			/* Free existing */
			Mem_Free(ptrs[slot]);
			ptrs[slot] = NULL;
		} else {
			/* Allocate new random size between 32 and 1024 */
			sizes[slot] = 32 + (rand() % 992);
			ptrs[slot] = Mem_Alloc(sizes[slot]);
			if (ptrs[slot] == NULL) {
				printf("  OOM at iteration %d\n", i);
				break;
			}
		}
	}
	
	/* Clean up all */
	for (int i = 0; i < MAX_POINTERS; i++) {
		if (ptrs[i]) Mem_Free(ptrs[i]);
	}
	
	/* Verify memory integrity after stress */
	assert(Mem_CheckAllGuards() == 0);
	
	printf("  ✓ Stress test complete, no corruptions detected.\n");
}


int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(2) }); /* 2MB for stress testing */
	
	/* Seed with hardware timer for unique results each run */
	srand((unsigned int)RAMCAST_GETTIME());
	
	printf("========== ramcast Stress Tests ==========\n");
	test_managed_stress();
	printf("=========================================\n");
	printf("STRESS TEST PASSED!\n");
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_stress");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
