#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <ramcast.h>
#include <arch/timer.h>

#include <string.h>

#define EXTERNAL_RESERVATION_MB 5
#define RAMCAST_STRESS_ROUNDS 100
#define MAX_STRESS_ALLOC (1024 * 128)

void print_kos_stats() {
	struct mallinfo mi = mallinfo();
	printf("[KOS Native Heap] Used: %zu KB | Free: %zu KB\n", 
		   mi.uordblks / 1024, mi.fordblks / 1024);
}

int main(int argc, char **argv) {
	printf("--- ramcast External Pressure Test ---\n");
	print_kos_stats();

	// 1. Simulate "Hostile" External Reservation
	printf("===> Reserving %d MB via native malloc()...\n", EXTERNAL_RESERVATION_MB);
	void *external_ptr = malloc(EXTERNAL_RESERVATION_MB * 1024 * 1024);
	if (!external_ptr) {
		printf("FAILED: Could not reserve external memory!\n");
		return -1;
	}
	
	// Fill it to ensure physical pages are mapped
	memset(external_ptr, 0xAA, EXTERNAL_RESERVATION_MB * 1024 * 1024);
	print_kos_stats();

	// 2. Init ramcast AFTER external reservation
	printf("===> Initializing ramcast...\n");
	Mem_Init(0);
	Mem_InitManagedHeap(MEM_MB(8));
	Mem_Stats();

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
	Mem_Stats();
	print_kos_stats();

	// 4. Free external and check stats again
	printf("===> Freeing external reservation...\n");
	free(external_ptr);
	print_kos_stats();

	printf("Test complete. Spinning...\n");
	while(1);
	return 0;
}
