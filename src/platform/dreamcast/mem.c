#include <ramcast/ramcast.h>
#include <stdio.h>
#include <arch/arch.h>
#include <unistd.h>

#include "mem.h"

/* Linker symbol for end of program data */
extern char end[];

void dc_mem_reserve(uintptr_t *start, size_t *size, size_t requested_size) {
	uintptr_t linker_end = (uintptr_t)end;
	uintptr_t current_break = (uintptr_t)sbrk(0);
	uintptr_t ceiling = (uintptr_t)_arch_mem_top;

	/* Leave room at the top for the system stack */
	ceiling -= ramcast_stack_margin;

	if (RAMCAST_UNLIKELY(current_break >= ceiling)) {
		*start = 0;
		*size = 0;
		return;
	}

	/* Pool size = everything from current sbrk break up to the stack margin.
	 * requested_size != 0 is a ceiling (cooperative mode): reserve
	 * min(available, requested) and leave the rest to KOS. 0 = auto
	 * (reserve everything up to the margin). */
	size_t pool_size = ceiling - current_break;

	if (requested_size != 0 && requested_size < pool_size)
		pool_size = requested_size;

	/* Align pool size down to cache line */
	pool_size &= ~(RAMCAST_CACHE_LINE - 1);

	if (pool_size < RAMCAST_KB(64)) {
		*start = 0;
		*size = 0;
		return;
	}

	/*
	 * Reserve the pool from KOS's heap via sbrk.
	 * This pushes mm_sbrk's base past the pool, so KOS can never
	 * grow its heap into ramcast's territory — even with future
	 * malloc calls from drivers, threads, or the game itself.
	 */
	void *pool = sbrk((intptr_t)pool_size);
	if (RAMCAST_UNLIKELY(pool == (void*)-1)) {
		*start = 0;
		*size = 0;
		return;
	}

	/* Align pool start up to cache line (sbrk returns 4-byte aligned) */
	uintptr_t pool_start = (uintptr_t)pool;
	uintptr_t aligned = (pool_start + RAMCAST_CACHE_LINE - 1) & ~(RAMCAST_CACHE_LINE - 1);
	pool_size -= (aligned - pool_start);
	pool_start = aligned;

	*start = pool_start;
	*size = pool_size;

	printf("\n--- ramcast Hardware Audit ---\n");
	printf("  Linker 'end'   : 0x%08x\n", (unsigned int)linker_end);
	printf("  Current sbrk   : 0x%08x\n", (unsigned int)current_break);
	/* NOTE: integer sizes on purpose. ramcast_format_size() uses %.2f,
	 * and newlib's first float print (dtoa) mallocs ~4 KB from the KOS
	 * heap - which is already exhausted by design at this point (the
	 * pool was just reserved above it). That aborts boot with
	 * "Balloc succeeded" instead of printing. Keep this path float-free;
	 * the pretty printer is still fine everywhere else. */
	printf("  Pool (sbrk'd)  : 0x%08x - 0x%08x (%zu KB)\n",
	       (unsigned int)pool_start,
	       (unsigned int)(pool_start + pool_size),
	       pool_size / 1024);
	printf("  Stack Margin   : %zu KB\n", ramcast_stack_margin / 1024);
	printf("------------------------------\n");
}