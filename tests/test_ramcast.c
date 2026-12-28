#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <stdint.h>
#ifdef PLATFORM_LINUX
#include <sys/mman.h>
#endif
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
	assert(st.largest_free_block > 0);
	
	printf("  OK (Usage: %zu bytes)\n", st.total_used);
	
	Mem_Free(p);
}

void test_islands() {
	printf("Testing Islands...\n");
	ramcast_island_t island = Mem_CreateIsland("Test", 1024, 100, RAMCAST_ISL_STATIC);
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

/* Regression: Mem_BlockSize/Mem_Realloc must not dereference ptr-32 for
 * pointers that are not managed-heap blocks. A foreign pointer at a page
 * boundary has no readable header at ptr-32. */
void test_foreign_ptr() {
	printf("Testing foreign/island pointers to BlockSize/Realloc...\n");
#ifdef PLATFORM_LINUX
	char *base = mmap(NULL, 8192, PROT_READ|PROT_WRITE,
	                  MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	assert(base != MAP_FAILED);
	strcpy(base, "foreign");
	assert(Mem_BlockSize(base) == 0);
	assert(Mem_Realloc(base, 1024) == NULL);
	munmap(base, 8192);
#endif
	/* Island pointer: no per-block header, must be a clean 0/NULL. */
	ramcast_island_t isl = Mem_CreateIsland("ForeignIsl", 4096, 300, RAMCAST_ISL_STATIC);
	void *ip = Mem_IslandAlloc(isl, 128);
	assert(ip != NULL);
	assert(Mem_BlockSize(ip) == 0);
	assert(Mem_Realloc(ip, 256) == NULL);

	/* Realloc of a freed block must not resurrect it. */
	void *fp = Mem_Alloc(64);
	assert(fp != NULL);
	Mem_Free(fp);
	assert(Mem_Realloc(fp, 16) == NULL);
	printf("  OK\n");
}

void test_realloc_in_place() {
	printf("Testing Realloc in-place grow/shrink...\n");
	void *a = Mem_Alloc(64);
	assert(a != NULL);
	void *b = Mem_Alloc(64);
	assert(b != NULL);
	Mem_Free(b);

	void *a2 = Mem_Realloc(a, 256);
	assert(a2 == a); /* grew into the adjacent free block */
	assert(Mem_BlockSize(a2) >= 256);

	void *shrunk = Mem_Realloc(a2, 32);
	assert(shrunk == a2);
	assert(Mem_BlockSize(shrunk) == 32); /* tail split back to the free list */
	Mem_Free(shrunk);
	printf("  OK\n");
}

void test_guards() {
	printf("Testing Guards...\n");
	ramcast_island_t island = Mem_CreateIsland("GuardTest", 1024, 200, RAMCAST_ISL_STATIC);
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
	uint32_t sr_before;
	__asm__ __volatile__("stc sr, %0" : "=r" (sr_before));
#endif
	printf("========== ramcast Unit Tests ==========\n");
	
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(1) });
	
	test_initialization();
	test_islands();
	test_managed_heap();
	test_foreign_ptr();
	test_realloc_in_place();
	test_guards();
	
#ifdef PLATFORM_DREAMCAST
	/* Lock regression: every public path must leave the recursive IRQ
	 * depth at zero and restore the caller's interrupt mask. */
	assert(ram_irq_depth == 0);
	uint32_t sr_after;
	__asm__ __volatile__("stc sr, %0" : "=r" (sr_after));
	assert((sr_after & 0xF0) == (sr_before & 0xF0));
#endif

	printf("======================================\n");
	printf("ALL TESTS PASSED SUCCESSFULLY!\n");
	
	printf("\nTest complete.\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_ramcast");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
