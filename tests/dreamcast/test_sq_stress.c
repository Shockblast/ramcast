#include <stdio.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#endif
#include <arch/timer.h>

#define STRESS_BUFFER_SIZE RAMCAST_MB(8) /* 8MB of RAM */

void run_sq_stress_test() {
	void *buffer = Mem_Alloc(STRESS_BUFFER_SIZE);
	if (!buffer) {
		printf("Failed to allocate 8MB buffer\n");
		return;
	}

	printf("--- SQ Stress Test: Mass Writing (8MB) ---\n");

	/* Test 1: Write once (Burst) */
	uint64_t start = timer_ns_gettime64();
	Mem_ZeroSQ(buffer, STRESS_BUFFER_SIZE);
	uint64_t end = timer_ns_gettime64();
	printf("  Single 8MB Write: %llu ns\n", end - start);

	/* Test 2: Read-Immediately after SQ Write (The "Cache Poison" trap) */
	printf("\n--- SQ Trap Test: Immediate Read After SQ Write (10,000 iterations) ---\n");
	
	/* Warm up cache for comparison */
	volatile uint32_t *ptr = (volatile uint32_t *)buffer;
	volatile uint32_t sink;
	const int trap_iterations = 10000;
	
	/* Standard Zero + Read */
	start = timer_ns_gettime64();
	for(int i = 0; i < trap_iterations; i++) {
		Mem_Zero(buffer, 32); /* Standard memset */
		sink = *ptr;          /* Read immediately */
		(void)sink;           /* Silence 'unused but set' warning */
	}
	end = timer_ns_gettime64();
	uint64_t time_std = end - start;
	printf("  Standard Zero + Read: %llu ns\n", time_std);

	/* SQ Zero + Read (This should be slower or cause a stall) */
	start = timer_ns_gettime64();
	for(int i = 0; i < trap_iterations; i++) {
		Mem_ZeroSQ(buffer, 32); /* SQ Write */
		sink = *ptr;            /* Read immediately */
		(void)sink;             /* Silence 'unused but set' warning */
	}
	end = timer_ns_gettime64();
	uint64_t time_sq = end - start;
	printf("  SQ Zero + Read:       %llu ns\n", time_sq);
	
	if (time_std > 0) {
		printf("  Stall factor:         %.2fx slower (Normal for SQ immediate read)\n", (float)time_sq / (float)time_std);
	}

	printf("\n--- SQ Efficiency Test: 4KB Blocks (1,000 iterations) ---\n");
	const int efficiency_iterations = 1000;
	const size_t block_size = 4096;

	/* Standard Zero */
	start = timer_ns_gettime64();
	for(int i = 0; i < efficiency_iterations; i++) {
		Mem_Zero(buffer, block_size);
	}
	end = timer_ns_gettime64();
	uint64_t eff_std = end - start;
	printf("  Standard 4KB Zero: %llu ns\n", eff_std);

	/* SQ Zero */
	start = timer_ns_gettime64();
	for(int i = 0; i < efficiency_iterations; i++) {
		Mem_ZeroSQ(buffer, block_size);
	}
	end = timer_ns_gettime64();
	uint64_t eff_sq = end - start;
	printf("  SQ 4KB Zero:       %llu ns\n", eff_sq);

	if (eff_sq > 0) {
		printf("  Actual Gain:       %.2fx Faster\n", (float)eff_std / (float)eff_sq);
	}

	printf("\n[Analysis: Larger blocks dilute the QACR overhead, showing the true SQ throughput]\n");

	Mem_Free(buffer);
}

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(10) });

	printf("========== ramcast SQ Stress & Trap Test ==========\n");
	run_sq_stress_test();
	printf("==================================================\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_sq_stress");
	screen_halt();
#else
	while(1);
#endif
	return 0;
}
