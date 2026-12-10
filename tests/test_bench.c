#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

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
		uint64_t start = RAMCAST_GETTIME();
		memcpy(dst, src, size);
		standard_ns += (RAMCAST_GETTIME() - start);
	}
	uint64_t avg_standard = standard_ns / BENCH_ITERATIONS;
	printf("  Standard memcpy  (avg): %llu ns\n", (unsigned long long)avg_standard);
	
	/* 2. ramcast Mem_Copy (with libfastmem if enabled) */
	uint64_t ramcast_ns = 0;
	for (int i = 0; i < BENCH_ITERATIONS; i++) {
		uint64_t start = RAMCAST_GETTIME();
		Mem_Copy(dst, src, size);
		ramcast_ns += (RAMCAST_GETTIME() - start);
	}
	uint64_t avg_ramcast = ramcast_ns / BENCH_ITERATIONS;
	printf("  ramcast Mem_Copy (avg): %llu ns\n", (unsigned long long)avg_ramcast);
	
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
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(25) });
	printf("========== ramcast Performance Benchmarks ==========\n");
	
	benchmark_transfer(RAMCAST_KB(1));        /* 1 KB */
	benchmark_transfer(RAMCAST_KB(10));       /* 10 KB */
	benchmark_transfer(RAMCAST_KB(100));      /* 100 KB */
	benchmark_transfer(RAMCAST_MB(1));     /* 1 MB */
	benchmark_transfer(RAMCAST_MB(5)); /* 5 MB */
	benchmark_transfer(RAMCAST_MB(10));/* 10 MB */
	
	printf("==================================================\n");
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_bench");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
