#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

#ifdef PLATFORM_DREAMCAST
#include <malloc.h>
#endif

#define EXTERNAL_RESERVATION_MB 5
#define RAMCAST_STRESS_ROUNDS 100
#define MAX_STRESS_ALLOC (1024 * 128)

void print_kos_stats() {
#ifdef PLATFORM_DREAMCAST
	struct mallinfo mi = mallinfo();
	printf("[KOS Native Heap] Used: %zu KB | Free: %zu KB\n",
		   mi.uordblks / 1024, mi.fordblks / 1024);
#else
	printf("[Native Heap] stats not available on Linux\n");
#endif
}

int main(int argc, char **argv) {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("--- ramcast External Pressure Test ---\n");
	print_kos_stats();

	// 1. Simulate "Hostile" External Reservation
	printf("===> Reserving %d MB via native malloc()...\n", EXTERNAL_RESERVATION_MB);
	void *external_ptr = malloc(RAMCAST_MB(EXTERNAL_RESERVATION_MB));
	if (!external_ptr) {
		printf("FAILED: Could not reserve external memory!\n");
		return -1;
	}

	memset(external_ptr, 0xAA, RAMCAST_MB(EXTERNAL_RESERVATION_MB));
	print_kos_stats();

	// 2. Init ramcast AFTER external reservation
	printf("===> Initializing ramcast...\n");
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(8) });
	Mem_Stats(stdout, 0);

	// 3. Stress Test with Random Allocations
	printf("===> Starting Random Stress Test (Quake-like behavior)...\n");
	void *ptrs[64] = {0};
	int total_allocs = 0;

	for (int i = 0; i < RAMCAST_STRESS_ROUNDS; i++) {
		int idx = rand() % 64;
		
		if (ptrs[idx]) {
			Mem_Free(ptrs[idx]);
			ptrs[idx] = NULL;
		} else {
			size_t size = (rand() % MAX_STRESS_ALLOC) + 32;
			ptrs[idx] = Mem_Alloc(size);
			if (ptrs[idx]) {
				memset(ptrs[idx], (uint8_t)i, size);
				total_allocs++;
			}
		}
	}

	printf("===> Done! Performed %d successful stress allocations.\n", total_allocs);
	Mem_Stats(stdout, 0);
	print_kos_stats();

	// 4. Free external and check stats again
	printf("===> Freeing external reservation...\n");
	free(external_ptr);
	print_kos_stats();

	printf("Test complete. Spinning...\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_external_pressure");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
