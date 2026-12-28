#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <ramcast/ramcast.h>
#include "platform/platform.h"

#ifdef PLATFORM_DREAMCAST
#include <arch/arch.h>
#include <kos/dbgio.h>
#endif

RAMCAST_ATTR_COLD const char *ramcast_format_size(size_t bytes) {
	static char bufs[4][32];
	static int idx = 0;
	char *buf = bufs[idx];
	idx = (idx + 1) % 4;

	/* Integer-only formatting on purpose: on Dreamcast the first
	 * float printf can malloc from the KOS heap, which may already
	 * be exhausted by the time stats are requested. */
	if (bytes >= RAMCAST_MB(1)) {
		size_t whole = bytes / RAMCAST_MB(1);
		size_t frac = ((bytes % RAMCAST_MB(1)) * 100) / RAMCAST_MB(1);
		snprintf(buf, 32, "%zu.%02zu MB", whole, frac);
	} else if (bytes >= 1024) {
		size_t whole = bytes / 1024;
		size_t frac = ((bytes % 1024) * 100) / 1024;
		snprintf(buf, 32, "%zu.%02zu KB", whole, frac);
	} else {
		snprintf(buf, 32, "%zu B", bytes);
	}
	return buf;
}

RAMCAST_ATTR_COLD float ramcast_percentage(size_t part, size_t total) {
	if (RAMCAST_UNLIKELY(total == 0)) return 0.0f;
	return (part * 100.0f) / total;
}

#ifdef PLATFORM_DREAMCAST
extern uint32_t _arch_mem_top;
#endif

RAMCAST_ATTR_HOT size_t Mem_GetTotalRAM(void) {
#ifdef PLATFORM_DREAMCAST
	return (size_t)_arch_mem_top - RAMCAST_RAM_BASE;
#else
	if (ramcast_pool_total > 0)
		return ramcast_pool_total;
	return RAMCAST_MB(32);
#endif
}

RAMCAST_ATTR_COLD void Mem_GetStats(MemStats *stats) {
	if (!stats) return;
	memset(stats, 0, sizeof(*stats));

	if (!ramcast_pool) return;

	RAMCAST_LOCK();
	stats->total_ram = ramcast_pool_total;
	stats->total_islands = 0;

	size_t total_used = 0;
	size_t largest_free = 0, total_free = 0;
	struct ramcast_island_s *curr = ramcast_island_head;
	while (curr) {
		if (curr->magic != RAMCAST_ISLAND_MAGIC) break;
		size_t used = curr->used + (curr->size - curr->high);
		if (curr->strategy == RAMCAST_STRATEGY_MANAGED && curr->tag == RC_TAG_NONE) {
			used = 0;
			ramcast_block_t *block = ramcast_fast_head;
			while (block) {
				if (!block->free) {
					used += block->size + sizeof(ramcast_block_t);
				} else if (block->free == 1) {
					total_free += block->size;
					if (block->size > largest_free)
						largest_free = block->size;
				}
				block = block->next;
			}
			stats->managed_used = used;
			stats->managed_free = (curr->size > used) ? curr->size - used : 0;
		}
		total_used += used;
		stats->total_islands++;
		curr = curr->next;
	}
	stats->total_used = total_used;
	/* Honest free: what remains carvable from the pool above the
	 * current floor. Reserved-but-unused island space (including the
	 * System heap island) is neither used nor free, so total_used +
	 * total_free intentionally does not equal total_ram. */
	size_t floor_used = ramcast_current_floor
		? (size_t)(ramcast_current_floor - ramcast_pool) : 0;
	stats->total_reserved = floor_used;
	stats->total_free = (stats->total_ram > floor_used)
		? stats->total_ram - floor_used : 0;

	/* Fragmentation score (accumulated during the managed scan above). */
	if (ramcast_fast_head) {
		stats->largest_free_block = largest_free;
		if (total_free > 0 && largest_free > 0)
			stats->fragmentation_score = (int)((1.0f - (float)largest_free / (float)total_free) * 100.0f);
	}
	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_COLD void Mem_GetTagStats(MemStats *stats, int tag) {
	if (!stats) return;
	memset(stats, 0, sizeof(*stats));

	if (!ramcast_pool) return;

	RAMCAST_LOCK();

	/* Islands with this tag: report used + capacity */
	struct ramcast_island_s *isl = ramcast_island_head;
	while (isl) {
		if (isl->magic == RAMCAST_ISLAND_MAGIC && isl->tag == tag) {
			stats->total_used += isl->used + (isl->size - isl->high);
			stats->total_ram += isl->size;
			stats->total_islands++;
		}
		isl = isl->next;
	}

	/* Managed heap blocks with this tag (no fixed capacity) */
	ramcast_block_t *block = ramcast_fast_head;
	while (block) {
		if (!block->free && block->tag == tag)
			stats->total_used += block->size + sizeof(ramcast_block_t);
		block = block->next;
	}

	stats->total_free = (stats->total_ram > stats->total_used)
		? stats->total_ram - stats->total_used : 0;

	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_COLD void Mem_Stats(FILE *out, int level) {
	if (!out) out = stdout;

	if (!ramcast_pool) {
		fprintf(out, "Memory system not initialized.\n");
		return;
	}

	RAMCAST_LOCK();
	MemStats st;
	Mem_GetStats(&st);

	(void)level;

	fprintf(out, "\n--- ramcast Memory Statistics ---\n");
	fprintf(out, "Total Available: %s\n", ramcast_format_size(st.total_ram));
	fprintf(out, "Stack Margin   : %s\n", ramcast_format_size(ramcast_stack_margin));
	fprintf(out, "\nActive Islands (%zu):\n", st.total_islands);
	fprintf(out, "----------------------------------------------------------------------\n");

	struct ramcast_island_s *curr = ramcast_island_head;
	while (curr) {
		if (curr->magic != RAMCAST_ISLAND_MAGIC) break;
		size_t used = curr->used + (curr->size - curr->high);
		if (curr->strategy == RAMCAST_STRATEGY_MANAGED && curr->tag == RC_TAG_NONE)
			used = st.managed_used;
		fprintf(out, "  %-16s [%c] Tag %-6d %-12s / %-12s\n",
			   curr->name[0] ? curr->name : "NONAME",
			   curr->type == RAMCAST_ISL_STATIC ? 'S' : 'T',
			   curr->tag,
			   ramcast_format_size(used),
			   ramcast_format_size(curr->size));
		curr = curr->next;
	}
	fprintf(out, "----------------------------------------------------------------------\n");
	fprintf(out, "Total Used  : %s\n", ramcast_format_size(st.total_used));
	fprintf(out, "Reserved    : %s\n", ramcast_format_size(st.total_reserved));
	fprintf(out, "Total Free  : %s\n", ramcast_format_size(st.total_free));
	if (st.fragmentation_score >= 0)
		fprintf(out, "Fragmentation: %d/100\n", st.fragmentation_score);
#ifdef PLATFORM_DREAMCAST
	size_t floor_used = ramcast_current_floor - ramcast_pool;
	size_t kos_overhead = ramcast_pool - (uint8_t *)RAMCAST_RAM_BASE;
	fprintf(out, "KOS + Binary: %s\n", ramcast_format_size(kos_overhead));
	fprintf(out, "Total Reserved: %s\n", ramcast_format_size(floor_used + kos_overhead));
#endif
	fprintf(out, "---------------------------------\n\n");
	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_COLD void Mem_DumpTag(int tag, size_t min_size) {
	/* On-demand diagnostic: printf unconditionally (not RAMCAST_LOG, which
	 * is compiled out of quiet builds). Only runs when the user asks. */
	printf("--- Memory Dump (Tag %d, Min Size %zu) ---\n", tag, min_size);
	if (!ramcast_pool) return;
	RAMCAST_LOCK();
	ramcast_block_t *block = ramcast_fast_head;
	while(block) {
		if (!block->free && block->tag == tag && block->size >= min_size) {
			uint8_t *data __attribute__((unused)) = (uint8_t *)(block + 1);
			printf("  %p: %zu bytes | ", (void *)data, block->size);
			for (size_t i = 0; i < 8 && i < block->size; i++) printf("%02x ", data[i]);
			printf("\n");
		}
		block = block->next;
	}
	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_COLD void Mem_DumpMap(void) {
	platform_dump_map();
}

RAMCAST_ATTR_COLD void Mem_Check(const char *label) {
	RAMCAST_LOCK();
	ramcast_block_t *curr = ramcast_fast_head;
	ramcast_block_t *prev = NULL;
	while (curr) {
		if (RAMCAST_UNLIKELY(curr->magic != RAMCAST_BLOCK_MAGIC || curr->sentinel != RAMCAST_BLOCK_SENTINEL)) {
			RAMCAST_LOG("\n[RAMCAST ERROR] Mem_Check(%s) found corruption!\n", label);
			RAMCAST_LOG("  At Address: %p\n", (void*)curr);
			RAMCAST_LOG("  Magic   : 0x%08X (Expected 0x%08X)\n", (unsigned int)curr->magic, (unsigned int)RAMCAST_BLOCK_MAGIC);
			RAMCAST_LOG("  Sentinel: 0x%08X (Expected 0x%08X)\n", (unsigned int)curr->sentinel, (unsigned int)RAMCAST_BLOCK_SENTINEL);
			RAMCAST_LOG("  Tag     : %d\n", curr->tag);
			RAMCAST_LOG("  Size    : %zu\n", curr->size);
			RAMCAST_UNLOCK();
			RAMCAST_ERROR(1, "Heap check failed.\n");
		}
		if (RAMCAST_UNLIKELY(curr->prev != prev)) {
			 RAMCAST_LOG("\n[RAMCAST ERROR] Mem_Check(%s) Broken Linkage!\n", label);
			 RAMCAST_LOG("  At Address: %p\n", (void*)curr);
			 RAMCAST_LOG("  Curr->prev: %p\n", (void*)curr->prev);
			 RAMCAST_LOG("  Actual prev: %p\n", (void*)prev);
			 RAMCAST_UNLOCK();
			 RAMCAST_ERROR(1, "Heap check failed.\n");
		}
		prev = curr;
		curr = curr->next;
	}

	if (Mem_VerifyCanaries(label) > 0) {
		RAMCAST_UNLOCK();
		RAMCAST_ERROR(1, "Canary corruption detected.\n");
	}

	RAMCAST_UNLOCK();
}
