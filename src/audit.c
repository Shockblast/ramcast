#include <arch/arch.h>
#include <ramcast.h>
#include <ramcast/audit.h>
#include <stdio.h>

/* Linker symbol for end of program data */
extern char end[];

MEM_ATTR_COLD void ram_audit(uintptr_t *start, size_t *size) {
	uintptr_t real_end = (uintptr_t)end;
	uintptr_t floor = real_end;
	uintptr_t ceiling = (uintptr_t)_arch_mem_top;
	
	/* 
	 * Safety: Skip past the end of the program by a generous margin.
	 * KOS often uses memory immediately after 'end' for its own heap or
	 * other internal buffers.
	 */
	floor += KOS_HEAP_SAFETY_MARGIN;
	
	/* Align floor to cache lines for performance */
	floor = (uintptr_t)MEM_ALIGN_UP(floor, SH4_CACHE_LINE);
	
	/* Leave room at the top for the system stack */
	ceiling -= STACK_SAFETY_MARGIN;

	if (MEM_UNLIKELY(floor >= ceiling)) {
		*start = 0;
		*size = 0;
		return;
	}

	*start = floor;
	*size = ceiling - floor;

	size_t kos_usage = floor - RAM_BASE_ADDRESS;

	/* Log the findings */
	printf("\n--- ramcast Hardware Audit ---\n");
	printf("  Linker 'end'  : 0x%08x\n", (unsigned int)real_end);
	printf("  Safety Margin : %d KB\n", KOS_HEAP_SAFETY_MARGIN / 1024);
	printf("  Pool Start    : 0x%08x\n", (unsigned int)floor);
	printf("  RAM Ceiling   : 0x%08x\n", (unsigned int)ceiling);
	printf("  KOS + Binary  : %s\n", mem_format_size(kos_usage));
	printf("  User Available: %s\n", mem_format_size(*size));
	printf("------------------------------\n");
}
