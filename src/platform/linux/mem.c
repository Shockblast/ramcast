#include <ramcast/ramcast.h>
#include <stdio.h>
#include <stdlib.h>

#include "mem.h"

void linux_mem_reserve(uintptr_t *start, size_t *size, size_t requested_size) {
	/* Host simulation: allocate a pool of the size requested via Mem_Init
	 * (or 32 MB by default) with posix_memalign so the same allocator code
	 * runs natively on Linux. */
	if (requested_size == 0) {
		requested_size = RAMCAST_MB(32);
	}
	*size = requested_size;

	void *aligned_ptr = NULL;
	if (posix_memalign(&aligned_ptr, 32, *size) != 0) {
		perror("ramcast: posix_memalign failed");
		exit(1);
	}
	*start = (uintptr_t)aligned_ptr;
	printf("\n--- ramcast PC Simulation Audit ---\n");
	printf("  Pool Start    : 0x%p\n", (void*)*start);
	printf("  User Available: %s\n", ramcast_format_size(*size));
	printf("------------------------------\n");
}