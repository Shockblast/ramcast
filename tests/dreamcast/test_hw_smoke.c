/* test_hw_smoke.c — Minimal staged bring-up for real Dreamcast hardware.
 *
 * Bisects "everything crashes on HW" in ONE SD round-trip: each stage prints
 * a marker BEFORE doing its work, so the last visible marker tells exactly
 * which stage died (video/screen, audit/Mem_Init, island, alloc, halt).
 *
 * Dreamcast-only (tests/dreamcast/). PC never builds this file.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <malloc.h>
#include <unistd.h>
#include <ramcast/ramcast.h>
#include <arch/arch.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#endif

int main(void)
{
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("S0: video+screen OK\n");

#ifdef PLATFORM_DREAMCAST
	printf("S1: sbrk=%p top=0x%08x\n",
	       sbrk(0), (unsigned int)_arch_mem_top);
#endif

	printf("S2: calling Mem_Init (heap 1MB)...\n");
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(1) });
	printf("S3: Mem_Init OK pool=%luKB\n",
	       (unsigned long)(ramcast_pool_total / 1024));

	printf("S4: creating island...\n");
	ramcast_island_t isl = Mem_CreateIsland("Smoke", RAMCAST_KB(64), 77,
					    RAMCAST_ISL_STATIC);
	if (!isl) {
		printf("S4: island NULL -> FAIL\n");
#ifdef PLATFORM_DREAMCAST
		screen_verdict(0, "test_hw_smoke");
		screen_halt();
#else
		while (1);
#endif
		return 1;
	}
	printf("S5: island OK, bump alloc...\n");
	void *p = Mem_IslandAlloc(isl, 1024);
	if (!p) {
		printf("S5: alloc NULL -> FAIL\n");
#ifdef PLATFORM_DREAMCAST
		screen_verdict(0, "test_hw_smoke");
		screen_halt();
#else
		while (1);
#endif
		return 1;
	}
	memset(p, 0x5A, 1024);
	printf("S6: write+readback %s\n",
	       (((uint8_t *)p)[0] == 0x5A && ((uint8_t *)p)[1023] == 0x5A)
	       ? "OK" : "MISMATCH");

	printf("S7: managed alloc/free...\n");
	void *m = Mem_Alloc(2048);
	if (!m) {
		printf("S7: managed NULL -> FAIL\n");
#ifdef PLATFORM_DREAMCAST
		screen_verdict(0, "test_hw_smoke");
		screen_halt();
#else
		while (1);
#endif
		return 1;
	}
	Mem_Free(m);
	printf("S8: all stages OK\n");

#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_hw_smoke");
	screen_halt();
#else
	while (1);
#endif
	return 0;
}
