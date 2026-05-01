#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include <arch/timer.h>

/* Use non-standard KOS includes for timer precision if needed, but arch/timer is fine */

#define CHUNK_SIZE (MEM_MB(2))
#define ITERATIONS 50

/* Modern ANSI Colors */
#define C_RESET  "\033[0m"
#define C_RED    "\033[31m"
#define C_GREEN  "\033[32m"
#define C_CYAN   "\033[36m"
#define C_BOLD   "\033[1m"
#define C_YELLOW "\033[33m"

void print_bar(double val, double max, const char *color) {
	int width = 30;
	int fill = (int)((val / max) * width);
	printf("%s[", color);
	for(int i=0; i<width; i++) {
		if (i < fill) printf("=");
		else printf(" ");
	}
	printf("]%s", C_RESET);
}

void run_benchmark() {
	/* Create a dedicated island for benchmarking to ensure we have space */
	mem_island_t bench_island = Mem_CreateIsland("Bench", (CHUNK_SIZE * 2) + 1024, 999, ISL_STATIC);
	
	uint8_t *buffer = (uint8_t *)Mem_IslandAlloc(bench_island, CHUNK_SIZE);
	
	if (!buffer) {
		printf(C_RED "ERROR: OOM!\n" C_RESET);
		return;
	}

	/* Verify Alignment (Critical for SQ) */
	if (((uintptr_t)buffer & 31) != 0) {
		printf(C_RED "ERROR: Buffer not 32-bye aligned!\n" C_RESET);
		return;
	}

	printf(C_CYAN "Benchmark Config: %d MB Buffer | %d Iterations\n", (int)(CHUNK_SIZE/MEM_MB(1)), ITERATIONS);
	printf("Total Throughput Test: %d MB processed\n\n" C_RESET, (int)((CHUNK_SIZE * ITERATIONS)/MEM_MB(1)));

	/* --- TEST 1: Standard memset --- */
	uint64_t start = timer_ns_gettime64();
	for (int i=0; i<ITERATIONS; i++) {
		memset(buffer, 0, CHUNK_SIZE);
	}
	uint64_t t_std = timer_ns_gettime64() - start;
	double mb_sec_std = ((double)(CHUNK_SIZE * ITERATIONS) / (double)MEM_MB(1)) / ((double)t_std / 1000000000.0);

	/* --- TEST 2: Hardware SQ (Mem_ZeroSQ) --- */
	start = timer_ns_gettime64();
	for (int i=0; i<ITERATIONS; i++) {
		Mem_ZeroSQ(buffer, CHUNK_SIZE);
	}
	uint64_t t_sq = timer_ns_gettime64() - start;
	double mb_sec_sq = ((double)(CHUNK_SIZE * ITERATIONS) / (double)MEM_MB(1)) / ((double)t_sq / 1000000000.0);


	/* --- REPORT --- */
	printf(C_BOLD "Standard memset (CPU Cache):" C_RESET "\n");
	print_bar(mb_sec_std, mb_sec_sq * 1.2, C_YELLOW);
	printf(" %.2f MB/s\n\n", mb_sec_std);

	printf(C_BOLD "ramcast Mem_ZeroSQ (Store Queue):" C_RESET "\n");
	print_bar(mb_sec_sq, mb_sec_sq * 1.2, C_GREEN);
	printf(" %.2f MB/s " C_GREEN "(%.2fx Faster)" C_RESET "\n", mb_sec_sq, mb_sec_sq / mb_sec_std);

	printf("\n" C_CYAN "-- COPY BENCHMARK --" C_RESET "\n");

	uint8_t *src_buf = (uint8_t *)Mem_IslandAlloc(bench_island, CHUNK_SIZE);
	if (!src_buf) {
		printf(C_RED "ERROR: OOM for SRC buffer!\n" C_RESET);
		Mem_DestroyIsland(bench_island);
		return;
	}

	/* --- TEST 3: Standard memcpy --- */
	start = timer_ns_gettime64();
	for (int i=0; i<ITERATIONS; i++) {
		memcpy(buffer, src_buf, CHUNK_SIZE);
	}
	uint64_t t_cpy_std = timer_ns_gettime64() - start;
	double mb_sec_cpy_std = ((double)(CHUNK_SIZE * ITERATIONS) / (double)MEM_MB(1)) / ((double)t_cpy_std / 1000000000.0);

	/* --- TEST 4: Hardware copy SQ (Mem_CopySQ) --- */
	start = timer_ns_gettime64();
	for (int i=0; i<ITERATIONS; i++) {
		Mem_CopySQ(buffer, src_buf, CHUNK_SIZE);
	}
	uint64_t t_cpy_sq = timer_ns_gettime64() - start;
	double mb_sec_cpy_sq = ((double)(CHUNK_SIZE * ITERATIONS) / (double)MEM_MB(1)) / ((double)t_cpy_sq / 1000000000.0);

	printf(C_BOLD "Standard memcpy (CPU Cache):" C_RESET "\n");
	print_bar(mb_sec_cpy_std, mb_sec_cpy_sq * 1.2 > mb_sec_cpy_std * 1.2 ? mb_sec_cpy_sq * 1.2 : mb_sec_cpy_std * 1.2, C_YELLOW);
	printf(" %.2f MB/s\n\n", mb_sec_cpy_std);

	printf(C_BOLD "ramcast Mem_CopySQ (Store Queue):" C_RESET "\n");
	print_bar(mb_sec_cpy_sq, mb_sec_cpy_sq * 1.2 > mb_sec_cpy_std * 1.2 ? mb_sec_cpy_sq * 1.2 : mb_sec_cpy_std * 1.2, mb_sec_cpy_sq > mb_sec_cpy_std ? C_GREEN : C_RED);
	printf(" %.2f MB/s " C_GREEN "(%.2fx relative to libc)" C_RESET "\n", mb_sec_cpy_sq, mb_sec_cpy_sq / mb_sec_cpy_std);
	
	printf("\n" C_CYAN "-- Analysis --" C_RESET "\n");
	printf("SQ writes bypass L1 cache, preventing cache pollution.\n");
	printf("This leaves the CPU cache hot for game logic.\n");

	Mem_DestroyIsland(bench_island);
}

int main() {
	Mem_Init(0);
	
	printf("\n" C_BOLD "========== ramcast Performance Benchmark ==========" C_RESET "\n");
	
	#if defined(RAMCAST_USE_SQ) && defined(RAMCAST_USE_SYNCO)
		printf("Target: " C_GREEN "Hardware Mode (SQ + Synco Enabled)" C_RESET "\n");
	#elif defined(RAMCAST_USE_SQ)
		printf("Target: " C_YELLOW "Emulator Mode (SQ Enabled, Synco Disabled)" C_RESET "\n");
	#else
		printf("Target: " C_RED "Standard Mode (Generic C Fallback)" C_RESET "\n");
	#endif

	run_benchmark();
	
	printf(C_BOLD "\n===================================================\n" C_RESET);
	
	/* Stall for screenshot */
	while(1);
	return 0;
}
