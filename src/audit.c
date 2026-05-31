#ifndef PLATFORM_PC
#include <arch/arch.h>
#endif
#include <ramcast.h>
#include <ramcast/audit.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#ifndef PLATFORM_PC
#include <arch/arch.h>
#endif

/* Linker symbol for end of program data */
extern char end[];

MEM_ATTR_COLD void ram_audit(uintptr_t *start, size_t *size, size_t stack_margin, size_t requested_size) {
#ifdef PLATFORM_PC
	/* PC Simulation: Use the size requested at runtime (via Mem_Init) 
	 * or default to 32MB if not specified. */
	if (requested_size == 0) {
		requested_size = MEM_MB(32);
	}
	*size = requested_size;

	void *aligned_ptr = NULL;
	if (posix_memalign(&aligned_ptr, 32, *size) != 0) {
		perror("ram_audit: posix_memalign failed");
		exit(1);
	}
	*start = (uintptr_t)aligned_ptr;
	printf("\n--- ramcast PC Simulation Audit ---\n");
	printf("  Pool Start    : 0x%p\n", (void*)*start);
	printf("  User Available: %s\n", mem_format_size(*size));
	printf("------------------------------\n");
#else
	uintptr_t linker_end = (uintptr_t)end;
	uintptr_t current_break = (uintptr_t)sbrk(0);
	uintptr_t ceiling = (uintptr_t)_arch_mem_top;
	
	/* Leave room at the top for the system stack */
	ceiling -= stack_margin;

	if (MEM_UNLIKELY(current_break >= ceiling)) {
		*start = 0;
		*size = 0;
		return;
	}

	/* Pool size = everything from current sbrk break up to the stack margin */
	size_t pool_size = ceiling - current_break;

	/* Align pool size down to cache line */
	pool_size &= ~(SH4_CACHE_LINE - 1);

	if (pool_size < MEM_KB(64)) {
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
	if (MEM_UNLIKELY(pool == (void*)-1)) {
		*start = 0;
		*size = 0;
		return;
	}

	/* Align pool start up to cache line (sbrk returns 4-byte aligned) */
	uintptr_t pool_start = (uintptr_t)pool;
	uintptr_t aligned = (pool_start + SH4_CACHE_LINE - 1) & ~(SH4_CACHE_LINE - 1);
	pool_size -= (aligned - pool_start);
	pool_start = aligned;

	*start = pool_start;
	*size = pool_size;

	printf("\n--- ramcast Hardware Audit ---\n");
	printf("  Linker 'end'   : 0x%08x\n", (unsigned int)linker_end);
	printf("  Current sbrk   : 0x%08x\n", (unsigned int)current_break);
	printf("  Pool (sbrk'd)  : 0x%08x - 0x%08x (%s)\n",
	       (unsigned int)pool_start,
	       (unsigned int)(pool_start + pool_size),
	       mem_format_size(pool_size));
	printf("  Stack Margin   : %s\n", mem_format_size(stack_margin));
	printf("------------------------------\n");
#endif
}
