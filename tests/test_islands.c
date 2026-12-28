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
	ramcast_island_t i1 = Mem_CreateIsland("I1", 1024, 1, RAMCAST_ISL_STATIC);
	ramcast_island_t i2 = Mem_CreateIsland("I2", 1024, 2, RAMCAST_ISL_STATIC);
	ramcast_island_t i3 = Mem_CreateIsland("I3", 1024, 3, RAMCAST_ISL_STATIC);
	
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
	ramcast_island_t primary = Mem_CreateIsland("Primary", 1024, 10, RAMCAST_ISL_STATIC);
	ramcast_island_t emergency = Mem_CreateIsland("Emergency", 4096, 20, RAMCAST_ISL_STATIC);
	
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

static void test_island_high_watermark() {
	printf("Testing High-End Temporary Allocations...\n");

	ramcast_island_t isl = Mem_CreateIsland("High", 4096, 40, RAMCAST_ISL_STATIC);
	assert(isl != NULL);
	assert(isl->used == 0);
	assert(isl->high == isl->size);
	assert(Mem_IslandHighMark(isl) == 4096);

	void *low = Mem_IslandAlloc(isl, 1024);
	assert(low != NULL);
	assert((uint8_t *)low == isl->base);
	assert(Mem_IslandMark(isl) == 1024);

	size_t mark0 = Mem_IslandHighMark(isl);
	assert(mark0 == 4096);

	void *high1 = Mem_IslandAllocHigh(isl, 512);
	assert(high1 != NULL);
	assert(((uintptr_t)high1 & 31) == 0);
	assert((uint8_t *)high1 == isl->base + 4096 - 512);
	assert(Mem_IslandHighMark(isl) == 3584);

	void *high2 = Mem_IslandAllocHigh(isl, 256);
	assert(high2 != NULL);
	assert(((uintptr_t)high2 & 31) == 0);
	assert((uint8_t *)high2 == isl->base + 3584 - 256);
	assert((uint8_t *)high2 + 256 == (uint8_t *)high1);
	assert(Mem_IslandHighMark(isl) == 3328);

	/* Gap is [1024, 3328) = 2304 bytes. */
	assert(Mem_IslandAlloc(isl, 2336) == NULL);
	assert(Mem_IslandAllocHigh(isl, 2336) == NULL);

	/* STATIC buffers respect the lowered `high` bound. */
	ramcast_buffer_t buf = Mem_BufferCreate(isl, "buf", 64, 40);
	assert(buf != NULL);
	assert(Mem_BufferData(buf) != NULL);
	assert((uint8_t *)Mem_BufferData(buf) + 64 <= (uint8_t *)high2);
	assert(Mem_BufferCreate(isl, "too_big", 2304, 40) == NULL);

	/* Stats report low bump + high-end temporaries. */
	size_t used = Mem_IslandMark(isl);
	MemStats st;
	Mem_GetTagStats(&st, 40);
	assert(st.total_ram == isl->size);
	assert(st.total_used == used + (isl->size - isl->high));

	/* HighRelease validates alignment, bounds and ordering. */
	assert(Mem_IslandHighRelease(isl, mark0 + 1) == -1);
	assert(Mem_IslandHighRelease(isl, 0) == -1);
	assert(Mem_IslandHighRelease(isl, used - 32) == -1);
	assert(Mem_IslandHighRelease(isl, used) == -1); /* < current high */

	/* Restore all high-end temporaries; low bump/buffers stay intact. */
	assert(Mem_IslandHighRelease(isl, mark0) == 0);
	assert(Mem_IslandHighMark(isl) == 4096);
	assert(Mem_IslandMark(isl) == used);
	assert(Mem_BufferData(buf) != NULL);
	assert(Mem_BufferSize(buf) == 64);

	/* Reclaimed range is reusable. */
	void *high3 = Mem_IslandAllocHigh(isl, isl->size - used);
	assert(high3 != NULL);
	assert(Mem_IslandHighMark(isl) == used);
	assert(Mem_IslandAllocHigh(isl, 32) == NULL);
	assert(Mem_IslandHighRelease(isl, mark0) == 0);

	/* Clear resets both ends and invalidates buffers. */
	Mem_ClearIsland(isl);
	assert(isl->used == 0 && isl->high == isl->size);
	assert(Mem_BufferData(buf) == NULL);

	/* low release cannot grow into active high-end temporaries. */
	assert(Mem_IslandAlloc(isl, 1024) != NULL);
	assert(Mem_IslandAllocHigh(isl, 512) != NULL);
	assert(Mem_IslandHighMark(isl) == 3584);
	assert(Mem_IslandRelease(isl, 4096) == -1);
	assert(Mem_IslandRelease(isl, 0) == 0);
	assert(Mem_IslandHighMark(isl) == 3584);
	assert(Mem_IslandHighRelease(isl, 4096) == 0);
	assert(Mem_IslandHighMark(isl) == 4096);

	printf("  ✓ High-end watermark checks passed\n");
}

void test_island_hardening() {
	printf("Testing Island Hardening...\n");

	ramcast_island_t isl = Mem_CreateIsland("Hard", 4096, 30, RAMCAST_ISL_STATIC);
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
	ramcast_island_t fa = Mem_CreateIsland("FA", 1024, 31, RAMCAST_ISL_STATIC);
	ramcast_island_t fb = Mem_CreateIsland("FB", 1024, 32, RAMCAST_ISL_STATIC);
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

	/* Clear, Erase and Release also clear named regions. */
	ramcast_island_t rc = Mem_CreateIsland("RegClear", RAMCAST_KB(64), 33,
	                                       RAMCAST_ISL_STATIC);
	assert(rc != NULL);
	assert(Mem_RegionCreate(rc, "c", rc->base, 1024, 1) != NULL);
	Mem_ClearIsland(rc);
	assert(Mem_RegionFirst(rc) == NULL);
	assert(Mem_RegionCreate(rc, "e", rc->base, 1024, 1) != NULL);
	Mem_EraseIsland(rc);
	assert(Mem_RegionFirst(rc) == NULL);
	assert(Mem_RegionCreate(rc, "rl", rc->base, 1024, 1) != NULL);
	assert(Mem_IslandRelease(rc, 0) == 0);
	assert(Mem_RegionFirst(rc) == NULL);

	printf("  ✓ Hardening checks passed\n");
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){0});
	printf("========== ramcast Island Logic Tests ==========\n");
	test_island_contiguity();
	test_island_high_watermark();
	test_adaptive_fallback();
	test_island_hardening();
	printf("==============================================\n");
	printf("ISLAND LOGIC VERIFIED!\n");
	printf("\nTest complete.\n");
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
