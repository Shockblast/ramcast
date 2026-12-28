#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

#define TEST_TAG (RC_TAG_USER_BASE + 42)
#define BUFFER_SIZE 256

void test_erase_logic() {
	printf("Testing Erase Logic (Physically wiping memory)...\n");

	/* 1. Test Managed Heap Erase */
	char *heap_data = (char *)Mem_AllocTagged(BUFFER_SIZE, TEST_TAG);
	strcpy(heap_data, "SECRET_DATA_DO_NOT_LEAK");
	printf("  Initial heap data: %s\n", heap_data);

	/* 2. Test Island Erase */
	ramcast_island_t island = Mem_CreateIsland("EraseTest", 1024, TEST_TAG, RAMCAST_ISL_STATIC);
	char *island_data = (char *)Mem_IslandAlloc(island, BUFFER_SIZE);
	strcpy(island_data, "ISLAND_SENSITIVE_INFO");
	printf("  Initial island data: %s\n", island_data);

	printf("\n  Executing Mem_EraseTag(%d)...\n", TEST_TAG);
	Mem_EraseTag(TEST_TAG);

	/* Verify heap (Note: reading freed memory is technically UB, 
	   but we are testing our specific allocator's hard wipe) */
	int heap_clean = 1;
	for(int i = 0; i < 32; i++) {
		if(heap_data[i] != 0) heap_clean = 0;
	}
	printf("  Heap memory wiped? %s\n", heap_clean ? "YES ✅" : "NO ❌");

	/* Verify island */
	int island_clean = 1;
	for(int i = 0; i < 32; i++) {
		if(island_data[i] != 0) island_clean = 0;
	}
	printf("  Island memory wiped? %s\n", island_clean ? "YES ✅" : "NO ❌");
	printf("  Island 'used' reset? %s\n", island->used == 0 ? "YES ✅" : "NO ❌");

	assert(heap_clean && island_clean && island->used == 0);
	printf("\nERASE LOGIC VERIFIED! No ghosts remaining.\n");
}

/* More than one RAMCAST_FREETAG_MAX_BATCH (512) exercises the multi-batch
 * loop and the "erasing" block state across unlock windows. */
#define BATCH_TEST_COUNT 600
static void test_erase_batches(void) {
	printf("Testing Erase across >512-block batches...\n");
	void *ptrs[BATCH_TEST_COUNT];
	for (int i = 0; i < BATCH_TEST_COUNT; i++) {
		ptrs[i] = Mem_AllocTagged(128, TEST_TAG);
		assert(ptrs[i] != NULL);
		memset(ptrs[i], 0xA5, 128);
	}
	Mem_EraseTag(TEST_TAG);
	for (int i = 0; i < BATCH_TEST_COUNT; i++) {
		const uint8_t *p = (const uint8_t *)ptrs[i];
		for (int j = 0; j < 128; j++)
			assert(p[j] == 0);
	}
	printf("  Batch erase OK (%d blocks wiped)\n", BATCH_TEST_COUNT);
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(1) });

	printf("========== ramcast Erase/Purge Tests ==========\n");
	test_erase_logic();
	test_erase_batches();
	printf("==============================================\n");
	
	printf("\nTest complete.\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_erase");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
