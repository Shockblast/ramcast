/* test_heap_bench.c — managed-heap allocator benchmark for real
 * Dreamcast hardware (and Flycast, for scan-count sanity only).
 *
 * Why this exists: first-fit from the head rescans every live block
 * below the first suitable hole on EVERY allocation. Whether that
 * matters on SH-4 depends on live block count and hole distribution,
 * which no PC or emulator timing can answer (Flycast timings do not
 * transfer: host prefetcher, JIT, and a virtual filesystem with no
 * seek latency). This bench measures alloc+free cost on the target
 * for controlled patterns:
 *
 *   A  hole at head   — churn block[0]
 *   B  hole at end    — churn block[N-1] (worst case for first-fit)
 *   C  churn          — free every 20th block, random slot churn (LCG)
 *   D  mixed sizes    — fill with mixed sizes, 5% holes, random churn
 *
 * Build twice and compare on the same hardware:
 *   1. default lib:        test_heap_bench.elf   (first-fit)
 *   2. -DRAMCAST_NEXT_FIT: test_heap_bench_nf.elf (roving cursor)
 *
 * Output is dual: tprintf mirrors every line to serial (dbgio) and
 * to the 640x480 screen. All formatting is integer-only: a float
 * printf after Mem_Init can malloc from the exhausted KOS heap.
 *
 * Suggested run on hardware (Dreamshell): prefer the .bin builds
 * (exec -b takes over the machine cleanly); .elf works too.
 * START held at the end returns to the verdict hold; reset reboots.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#endif

#define MAX_BLOCKS 8000
#define HEAP_BYTES RAMCAST_MB(8)

static void *ptrs[MAX_BLOCKS];

static uint64_t bench_now(void)
{
	return RAMCAST_GETTIME();
}

static void report(const char *tag, size_t size, int blocks,
		   int iter, uint64_t ns)
{
	printf("%s size=%uB n=%d iter=%d %llu ns/op\n", tag,
	       (unsigned int)size, blocks, iter,
	       (unsigned long long)(iter ? ns / (uint64_t)iter : 0));
}

static int fill(size_t size, int blocks)
{
	for (int i = 0; i < blocks; i++) {
		ptrs[i] = Mem_Alloc(size);
		if (!ptrs[i])
			return 0;
		((volatile uint8_t *)ptrs[i])[0] = 0xA5; /* touch */
	}
	return 1;
}

static void drain(int blocks)
{
	for (int i = 0; i < blocks; i++)
		if (ptrs[i]) { Mem_Free(ptrs[i]); ptrs[i] = NULL; }
}

static void run_size_case(size_t size, int blocks)
{
	if (!fill(size, blocks)) {
		printf("SKIP size=%uB n=%d (fill OOM)\n",
		       (unsigned int)size, blocks);
		drain(blocks);
		return;
	}

	/* A: hole at head */
	{
		const int iter = 20000;
		void *save = ptrs[0];
		uint64_t t0 = bench_now();
		for (int i = 0; i < iter; i++) {
			Mem_Free(ptrs[0]);
			ptrs[0] = Mem_Alloc(size);
			if (!ptrs[0]) break;
		}
		report("A head ", size, blocks, iter, bench_now() - t0);
		if (!ptrs[0]) ptrs[0] = save;
	}

	/* B: hole at end. Fewer iterations when the list is long: the
	 * per-op scan is what we measure, and 20000 x 8000 header
	 * visits would take minutes on SH-4. */
	{
		int iter = blocks >= 4000 ? 3000 : 20000;
		int last = blocks - 1;
		uint64_t t0 = bench_now();
		for (int i = 0; i < iter; i++) {
			Mem_Free(ptrs[last]);
			ptrs[last] = Mem_Alloc(size);
			if (!ptrs[last]) break;
		}
		report("B end  ", size, blocks, iter, bench_now() - t0);
	}

	/* C: 5% holes + random churn (deterministic LCG) */
	{
		const int iter = 20000;
		uint32_t s = 12345u;
		for (int i = 0; i < blocks; i += 20) {
			Mem_Free(ptrs[i]);
			ptrs[i] = NULL;
		}
		uint64_t t0 = bench_now();
		for (int i = 0; i < iter; i++) {
			s = s * 1664525u + 1013904223u;
			int idx = (int)((s >> 8) % (uint32_t)blocks);
			if (ptrs[idx]) {
				Mem_Free(ptrs[idx]);
				ptrs[idx] = NULL;
			}
			ptrs[idx] = Mem_Alloc(size);
			if (!ptrs[idx]) break;
		}
		report("C churn", size, blocks, iter, bench_now() - t0);
	}

	drain(blocks);
}

static void run_mixed_case(void)
{
	static const size_t sizes[] = { 32, 64, 128, 256, 1024 };
	const int blocks = 6000;
	const int iter = 40000;
	uint32_t s = 99991u;
	int ok = 1;

	for (int i = 0; i < blocks; i++) {
		ptrs[i] = Mem_Alloc(sizes[i % 5]);
		if (!ptrs[i]) { ok = 0; break; }
		((volatile uint8_t *)ptrs[i])[0] = 0x5A;
	}
	if (!ok) {
		printf("SKIP mixed (fill OOM)\n");
		drain(blocks);
		return;
	}
	for (int i = 0; i < blocks; i += 20) {
		Mem_Free(ptrs[i]);
		ptrs[i] = NULL;
	}

	uint64_t t0 = bench_now();
	for (int i = 0; i < iter; i++) {
		s = s * 1664525u + 1013904223u;
		int idx = (int)((s >> 8) % (uint32_t)blocks);
		size_t want = sizes[((s >> 20) % 5u)];
		if (ptrs[idx]) {
			Mem_Free(ptrs[idx]);
			ptrs[idx] = NULL;
		}
		ptrs[idx] = Mem_Alloc(want);
		if (!ptrs[idx]) break;
	}
	uint64_t ns = bench_now() - t0;
	printf("D mixed n=%d iter=%d %llu ns/op\n", blocks, iter,
	       (unsigned long long)(ns / (uint64_t)iter));

	drain(blocks);
}

int main(void)
{
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	Mem_Init(&(MemConfig){ .heap_size = HEAP_BYTES });

#ifdef RAMCAST_NEXT_FIT
	printf("=== heap bench: NEXT-FIT (roving cursor) ===\n");
#else
	printf("=== heap bench: FIRST-FIT (from head) ===\n");
#endif
	printf("heap=%uKB pool=%uKB (integer ns/op, alloc+free)\n",
	       (unsigned int)(HEAP_BYTES / 1024),
	       (unsigned int)(Mem_GetTotalRAM() / 1024));

	/* Size sweep: block count (scan length) and stride both vary.
	 * Live bytes stay below the 8 MB heap for every case. */
	run_size_case(32,              8000);
	run_size_case(128,             8000);
	run_size_case(RAMCAST_KB(1),   4000);
	run_size_case(RAMCAST_KB(16),   250);
	run_size_case(RAMCAST_KB(64),    64);
	run_mixed_case();

	Mem_Check("heap_bench end");
	printf("heap integrity OK\n");

#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_heap_bench");
	screen_halt();
#endif
	return 0;
}
