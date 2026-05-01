#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <ramcast.h>
#include <arch/timer.h>
#include "../src/ramcast_internal.h"

#define BENCH_ITERATIONS 100

void benchmark_transfer(size_t size) {
	void *src = Mem_Alloc(size);
	void *dst = Mem_Alloc(size);
	
	if (!src || !dst) {
		printf("OOM for size %s\n", mem_format_size(size));
		return;
	}

	memset(src, 0xAA, size); // Touch memory to ensure it's mapped/ready

	printf("Benchmarking %s transfer (%d iterations):\n", mem_format_size(size), BENCH_ITERATIONS);
	
	/* 1. Standard memcpy */
	uint64_t standard_ns = 0;
	for (int i = 0; i < BENCH_ITERATIONS; i++) {
		uint64_t start = timer_ns_gettime64();
		memcpy(dst, src, size);
		standard_ns += (timer_ns_gettime64() - start);
	}
	uint64_t avg_standard = standard_ns / BENCH_ITERATIONS;
	printf("  Standard memcpy  (avg): %llu ns\n", avg_standard);
	
	/* 2. ramcast Mem_Copy (with libfastmem if enabled) */
	uint64_t ramcast_ns = 0;
	for (int i = 0; i < BENCH_ITERATIONS; i++) {
		uint64_t start = timer_ns_gettime64();
		Mem_Copy(dst, src, size);
		ramcast_ns += (timer_ns_gettime64() - start);
	}
	uint64_t avg_ramcast = ramcast_ns / BENCH_ITERATIONS;
	printf("  ramcast Mem_Copy (avg): %llu ns\n", avg_ramcast);
	
	/* Calculate improvement */
	if (avg_ramcast > 0) {
		float gain = ((float)avg_standard / (float)avg_ramcast);
		printf("  >>> Improvement: %.2fx faster (%.1f%% reduction in time)\n", 
			   gain, (1.0f - ((float)avg_ramcast / (float)avg_standard)) * 100.0f);
	}
	
	Mem_Free(src);
	Mem_Free(dst);
	printf("\n");
}

int main() {
	Mem_Init(0);
	/* We need at least 20MB for the 10MB bench (src + dst) */
	Mem_InitManagedHeap(25 * 1024 * 1024); 
	printf("========== ramcast Performance Benchmarks ==========\n");
	
	benchmark_transfer(1 * 1024);        /* 1 KB */
	benchmark_transfer(10 * 1024);       /* 10 KB */
	benchmark_transfer(100 * 1024);      /* 100 KB */
	benchmark_transfer(1024 * 1024);     /* 1 MB */
	benchmark_transfer(5 * 1024 * 1024); /* 5 MB */
	benchmark_transfer(10 * 1024 * 1024);/* 10 MB */
	
	printf("==================================================\n");
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
