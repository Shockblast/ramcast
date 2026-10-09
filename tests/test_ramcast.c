#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

void test_initialization() {
	printf("Testing Initialization...\n");
	Mem_Init(&(MemConfig){0});
	MemStats st;
	void *p = Mem_Alloc(1024);
	assert(p != NULL);
	Mem_GetStats(&st);
	assert(st.total_used > 0);
	
	printf("  OK (Usage: %zu bytes)\n", st.total_used);
	
	Mem_Free(p);
}

void test_islands() {
	printf("Testing Islands...\n");
	mem_island_t island = Mem_CreateIsland("Test", 1024, 100, ISL_STATIC);
	assert(island != NULL);
	
	void *ptr1 = Mem_IslandAlloc(island, 256);
	assert(ptr1 != NULL);
	assert(island->used == 256);
	
	void *ptr2 = Mem_IslandAlloc(island, 1024); /* Should overflow */
	assert(ptr2 == NULL);
	
	Mem_ClearIsland(island);
	assert(island->used == 0);
	printf("  OK\n");
}

void test_managed_heap() {
	printf("Testing Managed Heap...\n");
	void *p1 = Mem_Alloc(64);
	assert(p1 != NULL);
	
	void *p2 = Mem_Alloc(64);
	assert(p2 != NULL);
	assert(p1 != p2);
	
	Mem_Free(p1);
	Mem_Free(p2);
	
	/* Allocation after free should reuse or coalesce */
	void *p3 = Mem_Alloc(128);
	assert(p3 != NULL);
	Mem_Free(p3);
	printf("  OK\n");
}

void test_guards() {
	printf("Testing Guards...\n");
	mem_island_t island = Mem_CreateIsland("GuardTest", 1024, 200, ISL_STATIC);
	assert(Mem_CheckGuards(island) == 1);
	
	/* Manual corruption of start guard (middle of the guard zone) */
	uint32_t *guard = (uint32_t *)((uint8_t *)island->base - (RAMCAST_ISLAND_GUARD_SIZE / 2));
	uint32_t old_val = *guard;
	*guard = 0xAAAAAAAA;
	
	assert(Mem_CheckGuards(island) == 0);
	
	/* Restore and check */
	*guard = old_val;
	assert(Mem_CheckGuards(island) == 1);
	printf("  OK\n");
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("========== ramcast Unit Tests ==========\n");
	
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(1) });
	
	test_initialization();
	test_islands();
	test_managed_heap();
	test_guards();
	
	printf("======================================\n");
	printf("ALL TESTS PASSED SUCCESSFULLY!\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_ramcast");
	screen_halt();
#else
	while(1);
#endif
	return 0;
}
