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

	if (bytes >= RAMCAST_MB(1)) snprintf(buf, 32, "%.2f MB", bytes / (double)RAMCAST_MB(1));
	else if (bytes >= 1024) snprintf(buf, 32, "%.2f KB", bytes / 1024.0);
	else snprintf(buf, 32, "%zu B", bytes);
	return buf;
}

RAMCAST_ATTR_COLD float ramcast_percentage(size_t part, size_t total) {
	if (RAMCAST_UNLIKELY(total == 0)) return 0.0f;
	return (part * 100.0f) / total;
}

RAMCAST_ATTR_COLD void Mem_Stats(void) {
	RAMCAST_LOG("\n--- ramcast Memory Statistics ---\n");
	if (RAMCAST_UNLIKELY(!ramcast_pool)) {
		RAMCAST_LOG("Memory system not initialized.\n");
		return;
	}

	RAMCAST_LOCK();
	RAMCAST_LOG("Total Available: %s\n", ramcast_format_size(ramcast_pool_total));
	RAMCAST_LOG("Current Floor  : 0x%p\n", (void*)ramcast_current_floor);
	RAMCAST_LOG("Stack Margin   : %s\n", ramcast_format_size(ramcast_stack_margin));

	RAMCAST_LOG("\nActive Islands:\n");
	RAMCAST_LOG("%-16s %-6s %-6s %-12s %-12s %-6s\n", "Name", "Type", "Tag", "Used", "Size", "Usage");
	RAMCAST_LOG("----------------------------------------------------------------------\n");

	size_t total_static_size = 0, total_static_used = 0;
	size_t total_transient_size = 0, total_transient_used = 0;

	struct ramcast_island_s *curr = ramcast_island_head;
	while (curr) {
		/* Safety magic check */
		if (curr->magic != RAMCAST_ISLAND_MAGIC) {
			RAMCAST_LOG("  [CORRUPT ISLAND ENTRY at %p]\n", (void*)curr);
			RAMCAST_UNLOCK();
			break;
		}

		size_t used = curr->used;
		
		/* If it's the managed heap island, calculate real usage from blocks */
		if (curr->strategy == MEM_STRATEGY_MANAGED && curr->tag == RC_TAG_NONE) {
			used = 0;
			ramcast_block_t *block = ramcast_fast_head;
			while (block) {
				if (!block->free) used += block->size + sizeof(ramcast_block_t);
				block = block->next;
			}
		}

		if (curr->type == ISL_STATIC) {
			total_static_size += curr->size;
			total_static_used += used;
		} else {
			total_transient_size += curr->size;
			total_transient_used += used;
		}

		float pct __attribute__((unused)) = ramcast_percentage(used, curr->size);
		RAMCAST_LOG("%-16s [%c]    %-6d %-12s %-12s %5.1f%%\n", 
				   curr->name[0] ? curr->name : "NONAME",
				   curr->type == ISL_STATIC ? 'S' : 'T',
				   curr->tag,
				   ramcast_format_size(used),
				   ramcast_format_size(curr->size),
				   pct);
		curr = curr->next;
	}
	RAMCAST_LOG("----------------------------------------------------------------------\n");
	RAMCAST_LOG("TOTALS:\n");
	RAMCAST_LOG("Static Islands   : Used: %-12s Size: %-12s (%5.1f%%)\n",
	            ramcast_format_size(total_static_used),
	            ramcast_format_size(total_static_size),
	            ramcast_percentage(total_static_used, total_static_size));
	RAMCAST_LOG("Transient Islands: Used: %-12s Size: %-12s (%5.1f%%)\n",
	            ramcast_format_size(total_transient_used),
	            ramcast_format_size(total_transient_size),
	            ramcast_percentage(total_transient_used, total_transient_size));
	RAMCAST_LOG("----------------------------------------------------------------------\n");
	
#ifdef PLATFORM_DREAMCAST
	size_t floor_used __attribute__((unused)) = ramcast_current_floor - ramcast_pool;
	size_t kos_overhead __attribute__((unused)) = ramcast_pool - (uint8_t *)RAMCAST_RAM_BASE;

	RAMCAST_LOG("KOS + Binary   : %s\n", ramcast_format_size(kos_overhead));
	RAMCAST_LOG("Islands Active : %s\n", ramcast_format_size(floor_used));
	RAMCAST_LOG("Total Reserved : %s (%.1f%% of total)\n", 
			   ramcast_format_size(floor_used + kos_overhead),
			   ramcast_percentage(floor_used + kos_overhead, ramcast_pool_total + kos_overhead));
#else
	RAMCAST_LOG("PC Emulation Mode\n");
#endif
	RAMCAST_UNLOCK();
	RAMCAST_LOG("---------------------------------\n\n");
}

#ifdef PLATFORM_DREAMCAST
extern uint32_t _arch_mem_top;
#endif

RAMCAST_ATTR_HOT size_t Mem_GetTotalRAM(void) {
#ifdef PLATFORM_DREAMCAST
	return (size_t)_arch_mem_top - RAMCAST_RAM_BASE;
#else
	/* On PC, return the actual pool size if initialized, else a default */
	if (ramcast_pool_total > 0)
		return ramcast_pool_total;
	return RAMCAST_MB(32);
#endif
}

RAMCAST_ATTR_HOT size_t Mem_GetTotalUsed(void) {
	size_t total = 0;
	RAMCAST_LOCK();
	struct ramcast_island_s *curr = ramcast_island_head;
	while (curr) {
		size_t used = curr->used;
		
		/* If it's the managed heap island, calculate real usage from blocks */
		if (curr->strategy == MEM_STRATEGY_MANAGED && curr->tag == RC_TAG_NONE) {
			used = 0;
			ramcast_block_t *block = ramcast_fast_head;
			while (block) {
				if (!block->free) used += block->size + sizeof(ramcast_block_t);
				block = block->next;
			}
		}
		
		total += used;
		curr = curr->next;
	}
	RAMCAST_UNLOCK();
	return total;
}

RAMCAST_ATTR_HOT size_t Mem_GetIslandUsed(int tag) {
	struct ramcast_island_s *island = ramcast_find_island_by_tag(tag);
	if (!island) return 0;
	
	size_t used = island->used;
	
	/* If it's the managed heap island, calculate real usage */
	if (island->strategy == MEM_STRATEGY_MANAGED && island->tag == RC_TAG_NONE) {
		used = 0;
		ramcast_block_t *block = ramcast_fast_head;
		while (block) {
			if (!block->free) used += block->size + sizeof(ramcast_block_t);
			block = block->next;
		}
	}
	return used;
}

RAMCAST_ATTR_HOT size_t Mem_GetIslandCapacity(int tag) {
	struct ramcast_island_s *island = ramcast_find_island_by_tag(tag);
	return island ? island->size : 0;
}

RAMCAST_ATTR_HOT size_t Mem_GetIslandFree(int tag) {
	struct ramcast_island_s *island = ramcast_find_island_by_tag(tag);
	if (!island) return 0;

	size_t used = island->used;

	/* If it's the managed heap island, calculate real usage from blocks */
	if (island->strategy == MEM_STRATEGY_MANAGED && island->tag == RC_TAG_NONE) {
		used = 0;
		ramcast_block_t *block = ramcast_fast_head;
		while (block) {
			if (!block->free) used += block->size + sizeof(ramcast_block_t);
			block = block->next;
		}
	}

	return island->size - used;
}

RAMCAST_ATTR_COLD void Mem_DumpTag(int tag, size_t min_size) {
	RAMCAST_LOG("--- Memory Dump (Tag %d, Min Size %zu) ---\n", tag, min_size);
	RAMCAST_LOCK();
	ramcast_block_t *block = ramcast_fast_head;
	while(block) {
		if (!block->free && block->tag == tag && block->size >= min_size) {
			uint8_t *data __attribute__((unused)) = (uint8_t *)(block + 1);
			RAMCAST_LOG("  %p: %zu bytes | ", (void *)data, block->size);
			for (int i = 0; i < 8 && i < block->size; i++) RAMCAST_LOG("%02x ", data[i]);
			RAMCAST_LOG("\n");
		}
		block = block->next;
	}
	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_COLD void Mem_DumpMap(void) {
	platform_dump_map();
}

RAMCAST_ATTR_COLD void Mem_Check(const char *label) {
	if (ramcast_in_mem_check) return;
	ramcast_in_mem_check = 1;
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

#if RAMCAST_CANARY_ENABLED
	if (Mem_VerifyCanaries(label) > 0) {
		RAMCAST_UNLOCK();
		RAMCAST_ERROR(1, "Canary corruption detected.\n");
	}
#endif

	RAMCAST_UNLOCK();
	ramcast_in_mem_check = 0;
}
