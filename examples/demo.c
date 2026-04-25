#include <stdio.h>
#include <string.h>
#include <ramcast.h>

/* Simple demo to show off ramcast features */
int main(int argc, char **argv) {
	printf("--- ramcast Demo Initialization ---\n");
	
	/* 1. Initialize System & Managed Heap explicitly */
	Mem_Init(0);
	Mem_InitManagedHeap(MEM_MB(1)); /* 1MB for this demo */

	mem_island_t world_island = Mem_CreateIsland("World", MEM_MB(2), 10, ISL_STATIC);
	Mem_CreateIsland("Graphics", MEM_MB(1), 20, ISL_STATIC);
	mem_island_t temp_island = Mem_CreateIsland("Temporary", MEM_KB(512), 30, ISL_TRANSIENT);
	
	printf("\n--- Initial Stats ---\n");
	Mem_Stats();
	
	/* 3. Allocate some memory from islands */
	printf("\nAllocating World Data...\n");
	void *map_data = Mem_IslandAlloc(world_island, MEM_MB(1));
	if (map_data) {
		/* Show off hardware-accelerated zeroing (Store Queues) */
		Mem_ZeroSQ(map_data, MEM_MB(1));
		printf("  Successfully allocated and zeroed 1MB in 'World' island.\n");
	}
	
	/* 4. Show the Managed Heap (Tag 0 / System Island) */
	printf("\nAllocating from Managed Heap (malloc style)...\n");
	void *p1 = Mem_Alloc(100);
	void *p2 = Mem_Alloc(200);
	printf("  Allocated p1 (%p) and p2 (%p)\n", p1, p2);
	
	Mem_Free(p1);
	printf("  Freed p1. Now p2 remains.\n");
	
	/* 5. Show Adaptive Fallback */
	printf("\nTesting Fallback (Filling 'Temporary' island)...\n");
	/* This will fill the 512KB island */
	Mem_IslandAlloc(temp_island, MEM_KB(510)); 
	
	/* This allocation SHOULD fallback to Graphics because Temporary is full */
	printf("Attempting adaptive allocation (Target: Temp, Fallback: Graphics)...\n");
	void *extra = Mem_AllocAdaptive(MEM_KB(128), 30, 20);
	if (extra) {
		printf("  Adaptive allocation succeeded! (Check stats to see where it landed)\n");
	}
	
	printf("\n--- Final Stats ---\n");
	Mem_Stats();
	
	printf("\n--- Guard Verification ---\n");
	int errors = Mem_CheckAllGuards();
	if (errors == 0) {
		printf("  All guards intact. System healthy!\n");
	} else {
		printf("  CRITICAL: %d guard violations detected!\n", errors);
	}
	
	printf("\nDemo Finished. [Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
