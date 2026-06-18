#include <ramcast/ramcast.h>
#include <arch/arch.h>
#include <dc/fb_console.h>
#include <unistd.h>

#include "stats.h"

void dc_dump_map(void) {
	const int SECTORS_PER_LINE = 8;
	const size_t SECTOR_SIZE = RAMCAST_KB(128); /* 128KB per sector */
	/* Cache boundaries to avoid calling sbrk(0) repeatedly */
	extern char end[];
	uintptr_t linker_end = (uintptr_t)end;
	uintptr_t current_sbrk = (uintptr_t)sbrk(0);
	uintptr_t mem_top = (uintptr_t)_arch_mem_top;
	uintptr_t stack_boundary = mem_top - ramcast_stack_margin;

	const size_t RAM_TOTAL = (mem_top - RAMCAST_RAM_BASE);
	const int TOTAL_MB = (int)((RAM_TOTAL + RAMCAST_MB(1) - 1) / RAMCAST_MB(1));

	dbgio_printf("\n--- Physical RAM Map (%zuMB Grid) ---\n", RAM_TOTAL / RAMCAST_MB(1));
	dbgio_printf("Legend: [B]inary, [H]eap(KOS), [I]sland, [M]anaged, [f]ree, [S]tack, [.]Empty\n");
	dbgio_printf("Line = 1MB | Character = 128KB\n\n");

	for (int mb = 0; mb < TOTAL_MB; mb++) {
		dbgio_printf("%02dMB: [", mb);

		for (int s = 0; s < SECTORS_PER_LINE; s++) {
			uintptr_t addr = RAMCAST_RAM_BASE + (mb * RAMCAST_MB(1)) + (s * SECTOR_SIZE);
			char c = '.';

			/* 1. Binary / KOS Static Area */
			if (addr < linker_end) {
				c = 'B';
			}
			/* 2. KOS Dynamic Heap (between binary and ramcast pool) */
			else if (addr < (uintptr_t)ramcast_pool) {
				c = 'H';
			}
			/* 3. Stack (top of memory, below _arch_mem_top) */
			else if (addr >= stack_boundary) {
				c = 'S';
			}
			/* 4. Walk all islands to see if this sector belongs to one */
			else {
				struct ramcast_island_s *isl = ramcast_island_head;
				while (isl) {
					uintptr_t isl_end = (uintptr_t)isl->base + isl->size;
					if (addr >= (uintptr_t)isl->base && addr < isl_end) {
						c = (isl->strategy == RAMCAST_STRATEGY_MANAGED) ? 'M' : 'I';
						break;
					}
					isl = isl->next;
				}
				/* 5. Free space (between islands, within pool) */
				if (c == '.' && addr >= (uintptr_t)ramcast_pool && addr < (uintptr_t)ramcast_current_floor) {
					c = 'f';
				}
			}
			dbgio_printf("%c", c);
		}
		dbgio_printf("] ");
		if ((mb + 1) % 4 == 0) dbgio_printf("\n"); /* Group every 4MB for better layout */
	}
	dbgio_printf("\n-------------------------------\n\n");
}