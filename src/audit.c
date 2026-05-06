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
	
	/* 
	 * Dynamic Floor Detection:
	 * Instead of just using the linker 'end', we use sbrk(0) to find where 
	 * the library heap actually ends currently. This accounts for memory 
	 * allocated by KOS or other libraries BEFORE Ramcast initializes.
	 */
	uintptr_t current_sbrk = (uintptr_t)sbrk(0);
	uintptr_t floor = current_sbrk;
	uintptr_t ceiling = (uintptr_t)_arch_mem_top;

	/* 
	 * Safety Margin:
	 * Even with sbrk(0), we add a small buffer for future small native 
	 * mallocs that might happen deep in KOS (e.g. filesystem drivers).
	 */
	floor += KOS_HEAP_SAFETY_MARGIN;
	
	/* Align floor to cache lines for performance */
	floor = (uintptr_t)(((floor) + (SH4_CACHE_LINE - 1)) & ~(SH4_CACHE_LINE - 1));
	
	/* Leave room at the top for the system stack */
	ceiling -= stack_margin;

	if (MEM_UNLIKELY(floor >= ceiling)) {
		*start = 0;
		*size = 0;
		return;
	}

	*start = floor;
	*size = ceiling - floor;

	/* Log the findings */
	printf("\n--- ramcast Hardware Audit ---\n");
	printf("  Linker 'end'  : 0x%08x\n", (unsigned int)linker_end);
	printf("  Current sbrk  : 0x%08x\n", (unsigned int)current_sbrk);
	printf("  Safety Margin : %d KB\n", KOS_HEAP_SAFETY_MARGIN / 1024);
	printf("  Pool Start    : 0x%08x\n", (unsigned int)floor);
	printf("  RAM Ceiling   : 0x%08x\n", (unsigned int)ceiling);
	printf("  KOS + Binary  : %s\n", mem_format_size(floor - RAM_BASE_ADDRESS));
	printf("  User Available: %s\n", mem_format_size(*size));
	printf("------------------------------\n");
#endif
}
