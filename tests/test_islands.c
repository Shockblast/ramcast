#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

void test_island_contiguity() {
	printf("Testing Sequential Island Contiguity...\n");
	
	/* Create several sequential islands */
	mem_island_t i1 = Mem_CreateIsland("I1", 1024, 1, ISL_STATIC);
	mem_island_t i2 = Mem_CreateIsland("I2", 1024, 2, ISL_STATIC);
	mem_island_t i3 = Mem_CreateIsland("I3", 1024, 3, ISL_STATIC);
	
	assert(i1 != NULL && i2 != NULL && i3 != NULL);
	
	/* In a sequential stacking system: 
	   i2 should be after i1 + overhead
	   i3 should be after i2 + overhead
	*/
	printf("  Island 1: %p\n", (void *)i1);
	printf("  Island 2: %p\n", (void *)i2);
	printf("  Island 3: %p\n", (void *)i3);
	
	assert((uintptr_t)i2 > (uintptr_t)i1);
	assert((uintptr_t)i3 > (uintptr_t)i2);
	
	printf("  ✓ Contiguity confirmed\n");
}

void test_adaptive_fallback() {
	printf("Testing Adaptive Fallback...\n");
	
	/* Create a small primary island and a larger fallback */
	mem_island_t primary = Mem_CreateIsland("Primary", 1024, 10, ISL_STATIC);
	mem_island_t emergency = Mem_CreateIsland("Emergency", 4096, 20, ISL_STATIC);
	
	/* 1. Fill primary */
	void *p1 = Mem_IslandAlloc(primary, 800);
	assert(p1 != NULL);
	
	/* 2. Try to allocate something that won't fit in primary (1024 - 800 = 224 remaining) */
	printf("  Attempting allocation that requires fallback...\n");
	void *p2 = Mem_AllocAdaptive(512, 10, 20);
	
	assert(p2 != NULL);
	/* Verify it landed in Emergency */
	assert((uint8_t *)p2 >= (uint8_t *)emergency->base);
	assert((uint8_t *)p2 < (uint8_t *)emergency->base + emergency->size);
	
	printf("  ✓ Fallback successful (Primary -> Emergency)\n");
}

void test_island_hardening() {
	printf("Testing Island Hardening...\n");

	mem_island_t isl = Mem_CreateIsland("Hard", 4096, 30, ISL_STATIC);
	assert(isl != NULL);
	assert(Mem_IslandAlloc(isl, 128) != NULL);

	size_t mark = Mem_IslandMark(isl);
	assert(mark == 128);
	/* Release must reject unaligned marks (would break 32B alignment). */
	assert(Mem_IslandRelease(isl, mark + 1) == -1);
	assert(Mem_IslandRelease(isl, 3) == -1);
	assert(Mem_IslandRelease(isl, mark) == 0);

	/* Huge sizes must fail cleanly instead of wrapping the bump check. */
	assert(Mem_IslandAlloc(isl, (size_t)-1) == NULL);
	assert(Mem_IslandAlloc(isl, (size_t)-1 - 16) == NULL);

	/* Destroying the fallback target clears the link on the primary. */
	mem_island_t fa = Mem_CreateIsland("FA", 1024, 31, ISL_STATIC);
	mem_island_t fb = Mem_CreateIsland("FB", 1024, 32, ISL_STATIC);
	assert(fa && fb);
	Mem_SetFallback(fa, fb);
	assert(fa->fallback == fb);
	Mem_DestroyIsland(fb);
	assert(fa->fallback == NULL);

	/* Destroying an island clears its named regions. */
	ramcast_region_t r = Mem_RegionCreate(isl, "r", isl->base, 1024, 1);
	assert(r != NULL);
	assert(Mem_RegionFirst(isl) == r);
	Mem_DestroyIsland(isl);
	assert(Mem_RegionFirst(isl) == NULL);

	printf("  ✓ Hardening checks passed\n");
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){0});
	printf("========== ramcast Island Logic Tests ==========\n");
	test_island_contiguity();
	test_adaptive_fallback();
	test_island_hardening();
	printf("==============================================\n");
	printf("ISLAND LOGIC VERIFIED!\n");
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_islands");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
