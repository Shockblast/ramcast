#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <ramcast.h>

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

#include <arch/timer.h>

int main() {
	Mem_Init(0);
	Mem_InitManagedHeap(2 * 1024 * 1024); /* 2MB for stress testing */
	
	/* Seed with hardware timer for unique results each run */
	srand((unsigned int)timer_ms_gettime64());
	
	printf("========== ramcast Stress Tests ==========\n");
	test_managed_stress();
	printf("=========================================\n");
	printf("STRESS TEST PASSED!\n");
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
