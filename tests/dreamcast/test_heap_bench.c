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
 * Output is triple: every line goes to the 640x480 screen, to serial
 * (dbgio, via tprintf), AND appended to /sd/heap_bench.log on the
 * serial-port SD card (KOS dc/sd + libkosfat FAT). The SD log is
 * the capture of record when no serial console is attached: run
 * both binaries, then read heap_bench.log off the card. Lines are
 * flushed after each case, outside the timed loops, so results
 * survive a hang/crash mid-bench as far as they were completed.
 *
 * The SD card is mounted and the log opened BEFORE Mem_Init: after
 * it, the KOS heap is exhausted by the ramcast pool and fopen/malloc
 * from the FAT layer would fail or abort. All formatting is
 * integer-only for the same reason (first float printf mallocs).
 *
 * Suggested run on hardware: prefer the .bin builds (exec -b takes
 * over the machine cleanly); .elf works too.
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#include <dc/sd.h>
#include <fat/fs_fat.h>
#include <kos/blockdev.h>
#endif

#define MAX_BLOCKS 8000
#define HEAP_BYTES RAMCAST_MB(8)
#define SD_LOG_PATH "/sd/heap_bench.log"

static void *ptrs[MAX_BLOCKS];

/* ---- SD card log (serial-port SD via KOS dc/sd + libkosfat) ---- */
static FILE *sd_log = NULL;
static int sd_mounted_by_us = 0;
static kos_blockdev_t sd_dev;
static uint8_t sd_partition_type = 0;

static void blog(const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	printf("%s", buf); /* tprintf: serial + screen on DC */

	if (sd_log) {
		fprintf(sd_log, "%s", buf);
	}
}

static void sd_log_flush(void)
{
	if (sd_log) {
		/* stdio is unbuffered and fflush covers the VFS layer;
		 * when we mounted the card ourselves, fs_fat_sync also
		 * forces the FAT sector cache to the media, so a reset
		 * after this point cannot lose completed cases. (KOS
		 * has no fsync(); for a loader-mounted /sd the driver's
		 * close path is the flush point.) */
		fflush(sd_log);
#ifdef PLATFORM_DREAMCAST
		/* Unconditional: if /sd is ours this forces the FAT
		 * caches to the card. If a loader mounted it with this
		 * same driver instance it syncs that too; if the
		 * loader uses a different driver it harmlessly
		 * returns ENOENT from our empty registry. */
		fs_fat_sync("/sd");
#endif
	}
}

static FILE *sd_open_log(void)
{
	FILE *f = fopen(SD_LOG_PATH, "a");
	if (f)
		setvbuf(f, NULL, _IONBF, 0); /* unbuffered: every write hits the driver */
	return f;
}

#ifdef PLATFORM_DREAMCAST
/* Returns 1 if the log is open. Tries, in order: an already-mounted
 * /sd (loader/Dreamshell), then our own mount, partition 0 ->
 * whole device.
 *
 * SINGLE interface only (SCIF by default, BENCH_SD_IF macro):
 * probing the other interface is not safe. The SCI backend polls
 * its status registers with no timeout (sci.c: while(!(SCSSR1 &
 * TDRE))), which hangs forever on hardware where that peripheral
 * is absent or unemulated (Flycast). The SCIF backend has bounded
 * waits (500 ms ready timeout). If your card is an SCI-type reader
 * and the log stays OFF, rebuild with -DBENCH_SD_IF=SD_IF_SCI. */
#ifndef BENCH_SD_IF
#define BENCH_SD_IF SD_IF_SCIF
#endif
static int sd_log_begin(void)
{
	printf("[step] sd: try open (already mounted?)\n");
	sd_log = sd_open_log();
	if (sd_log) {
		printf("[step] sd: already mounted, log open\n");
		return 1;
	}
	printf("[step] sd: fopen fail errno=%d\n", errno);

	printf("[step] sd: sd_init iface=%s...\n",
	       BENCH_SD_IF == SD_IF_SCIF ? "SCIF" : "SCI");
	sd_init_params_t params = { BENCH_SD_IF, true };
	if (sd_init_ex(&params)) {
		printf("[step] sd: sd_init FAILED (no card/iface)\n");
		return 0;
	}
	printf("[step] sd: sd_init ok, partition...\n");

	if (sd_blockdev_for_partition(0, &sd_dev, &sd_partition_type) &&
	    sd_blockdev_for_device(&sd_dev)) {
		printf("[step] sd: no partition/device errno=%d\n", errno);
		sd_shutdown();
		return 0;
	}

	if (fs_fat_init()) {
		printf("[step] sd: fs_fat_init FAILED errno=%d\n", errno);
		sd_shutdown();
		return 0;
	}

	printf("[step] sd: fs_fat_mount...\n");
	if (fs_fat_mount("/sd", &sd_dev, FS_FAT_MOUNT_READWRITE)) {
		printf("[step] sd: mount FAILED errno=%d "
		       "(exFAT card? RW refused?)\n", errno);
		fs_fat_shutdown();
		sd_shutdown();
		/* Maybe the loader mounted it after all / race: retry. */
		sd_log = sd_open_log();
		return sd_log != NULL;
	}
	sd_mounted_by_us = 1;
	printf("[step] sd: mounted by us\n");

	sd_log = sd_open_log();
	if (!sd_log)
		printf("[step] sd: fopen after mount FAILED errno=%d\n", errno);
	return sd_log != NULL;
}

static void sd_log_end(void)
{
	if (sd_log) {
		sd_log_flush();
		fclose(sd_log);
		sd_log = NULL;
	}
	if (sd_mounted_by_us) {
		fs_fat_unmount("/sd");
		fs_fat_shutdown();
		sd_shutdown();
		sd_mounted_by_us = 0;
	}
}
#else
static int sd_log_begin(void) { return 0; }
static void sd_log_end(void) { }
#endif

static uint64_t bench_now(void)
{
	return RAMCAST_GETTIME();
}

static void report(const char *tag, size_t size, int blocks,
		   int iter, uint64_t ns)
{
	blog("%s size=%uB n=%d iter=%d %llu ns/op\n", tag,
	     (unsigned int)size, blocks, iter,
	     (unsigned long long)(iter ? ns / (uint64_t)iter : 0));
	sd_log_flush();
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
		blog("SKIP size=%uB n=%d (fill OOM)\n",
		     (unsigned int)size, blocks);
		sd_log_flush();
		drain(blocks);
		return;
	}

	/* A: hole at head */
	{
		const int iter = 20000;
		uint64_t t0 = bench_now();
		for (int i = 0; i < iter; i++) {
			Mem_Free(ptrs[0]);
			ptrs[0] = Mem_Alloc(size);
			if (!ptrs[0]) break;
		}
		report("A head ", size, blocks, iter, bench_now() - t0);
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
		blog("SKIP mixed (fill OOM)\n");
		sd_log_flush();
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
	blog("D mixed n=%d iter=%d %llu ns/op\n", blocks, iter,
	     (unsigned long long)(ns / (uint64_t)iter));
	sd_log_flush();

	drain(blocks);
}

int main(void)
{
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	/* Mount SD + open the log BEFORE Mem_Init reserves the pool:
	 * afterwards the KOS heap is gone and FAT-layer mallocs fail. */
	printf("[step] bench start\n");
	int sd_ok = sd_log_begin();
	printf("[step] sd done ok=%d\n", sd_ok);
	if (sd_ok) {
		/* Warm the stdio buffer now, while heap still exists. */
		blog("--- heap_bench run --- (write test)\n");
		sd_log_flush();
		printf("[step] log warmup ftell=%ld\n",
		       sd_log ? (long)ftell(sd_log) : -1L);
	}

	blog("[step] Mem_Init...\n");
	sd_log_flush();
	Mem_Init(&(MemConfig){ .heap_size = HEAP_BYTES });
	blog("[step] Mem_Init done\n");

#ifdef RAMCAST_NEXT_FIT
	blog("=== heap bench: NEXT-FIT (roving cursor) ===\n");
#else
	blog("=== heap bench: FIRST-FIT (from head) ===\n");
#endif
	blog("heap=%uKB pool=%uKB (integer ns/op, alloc+free)\n",
	     (unsigned int)(HEAP_BYTES / 1024),
	     (unsigned int)(Mem_GetTotalRAM() / 1024));
	blog("SD log: %s\n", sd_ok ? SD_LOG_PATH : "OFF (screen only)");
	sd_log_flush();

	/* Size sweep: block count (scan length) and stride both vary.
	 * Live bytes stay below the 8 MB heap for every case. */
	run_size_case(32,              8000);
	run_size_case(128,             8000);
	run_size_case(RAMCAST_KB(1),   4000);
	run_size_case(RAMCAST_KB(16),   250);
	run_size_case(RAMCAST_KB(64),    64);
	run_mixed_case();

	Mem_Check("heap_bench end");
	blog("heap integrity OK\n");
	blog("=== heap bench end ===\n");
	sd_log_flush();

	/* Close/unmount before the verdict hold: after this the
	 * machine may be reset at any point without losing the log. */
	sd_log_end();
	printf("log %s on SD (%s)\n", sd_ok ? "saved" : "OFF",
	       sd_ok ? SD_LOG_PATH : "screen only");

#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_heap_bench");
	screen_halt();
#endif
	return 0;
}
