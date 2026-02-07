#include <stdio.h>
#include <ramcast.h>
#include "ramcast_internal.h"

MEM_ATTR_COLD const char *mem_format_size(size_t bytes) {
	static char bufs[4][32];
	static int idx = 0;
	char *buf = bufs[idx];
	idx = (idx + 1) % 4;

	if (bytes >= 1024 * 1024) snprintf(buf, 32, "%.2f MB", bytes / (1024.0 * 1024.0));
	else if (bytes >= 1024) snprintf(buf, 32, "%.2f KB", bytes / 1024.0);
	else snprintf(buf, 32, "%zu B", bytes);
	return buf;
}

MEM_ATTR_COLD float mem_percentage(size_t part, size_t total) {
	if (MEM_UNLIKELY(total == 0)) return 0.0f;
	return (part * 100.0f) / total;
}

MEM_ATTR_COLD void Mem_Stats(void) {
	RAMCAST_LOG("\n--- ramcast Memory Statistics ---\n");
	if (MEM_UNLIKELY(!mem_pool)) {
		RAMCAST_LOG("Memory system not initialized.\n");
		return;
	}

	RAMCAST_LOG("Total Available: %s\n", mem_format_size(mem_pool_total));
	RAMCAST_LOG("Current Floor  : 0x%08x\n", (unsigned int)mem_current_floor);
	RAMCAST_LOG("Stack Margin   : %s\n", mem_format_size(STACK_SAFETY_MARGIN));

	RAMCAST_LOG("\nActive Islands:\n");
	RAMCAST_LOG("%-16s %-12s %-12s %-12s %-6s\n", "Name", "Tag", "Used", "Size", "Usage");
	RAMCAST_LOG("------------------------------------------------------------\n");

	struct mem_island_s *curr = island_head;
	while (curr) {
		/* Safety magic check */
		if (curr->magic != MEM_ISLAND_MAGIC) {
			RAMCAST_LOG("  [CORRUPT ISLAND ENTRY at %p]\n", curr);
			break;
		}

		size_t used = curr->used;
		
		/* If it's the managed heap island, calculate real usage from blocks */
		if (curr->strategy == MEM_STRATEGY_MANAGED && curr->tag == RC_TAG_NONE) {
			used = 0;
			mem_block_t *block = fast_head;
			while (block) {
				if (!block->free) used += block->size + sizeof(mem_block_t);
				block = block->next;
			}
		}

		float pct = mem_percentage(used, curr->size);
		RAMCAST_LOG("%-16s %-12d %-12s %-12s %5.1f%%\n", 
				   curr->name[0] ? curr->name : "NONAME",
				   curr->tag,
				   mem_format_size(used),
				   mem_format_size(curr->size),
				   pct);
		curr = curr->next;
	}
	RAMCAST_LOG("------------------------------------------------------------\n");
	
	size_t floor_used = mem_current_floor - mem_pool;
	size_t kos_overhead = mem_pool - (uint8_t *)RAM_BASE_ADDRESS;

	RAMCAST_LOG("KOS + Binary   : %s\n", mem_format_size(kos_overhead));
	RAMCAST_LOG("Islands Active : %s\n", mem_format_size(floor_used));
	RAMCAST_LOG("Total Reserved : %s (%.1f%% of total)\n", 
			   mem_format_size(floor_used + kos_overhead),
			   mem_percentage(floor_used + kos_overhead, mem_pool_total + kos_overhead));
	RAMCAST_LOG("---------------------------------\n\n");
}

MEM_ATTR_HOT size_t Mem_GetTotalUsed(void) {
	size_t total = 0;
	struct mem_island_s *curr = island_head;
	while (curr) {
		total += curr->used;
		curr = curr->next;
	}
	return total;
}

MEM_ATTR_HOT size_t Mem_GetIslandUsed(int tag) {
	struct mem_island_s *island = find_island_by_tag(tag);
	return island ? island->used : 0;
}

MEM_ATTR_HOT size_t Mem_GetIslandCapacity(int tag) {
	struct mem_island_s *island = find_island_by_tag(tag);
	return island ? island->size : 0;
}

MEM_ATTR_HOT size_t Mem_GetIslandFree(int tag) {
	struct mem_island_s *island = find_island_by_tag(tag);
	return island ? (island->size - island->used) : 0;
}

MEM_ATTR_COLD void Mem_DumpTag(int tag, size_t min_size) {
	RAMCAST_LOG("--- Memory Dump (Tag %d, Min Size %zu) ---\n", tag, min_size);
	mem_block_t *block = fast_head;
	while(block) {
		if (!block->free && block->tag == tag && block->size >= min_size) {
			uint8_t *data = (uint8_t *)(block + 1);
			RAMCAST_LOG("  %p: %zu bytes | ", (void *)data, block->size);
			for (int i = 0; i < 8 && i < block->size; i++) RAMCAST_LOG("%02x ", data[i]);
			RAMCAST_LOG("\n");
		}
		block = block->next;
	}
}

MEM_ATTR_COLD void Mem_Check(const char *label) {
	if (in_mem_check) return;
	in_mem_check = 1;
	mem_block_t *curr = fast_head;
	mem_block_t *prev = NULL;
	while (curr) {
		if (MEM_UNLIKELY(curr->magic != MEM_BLOCK_MAGIC || curr->sentinel != MEM_BLOCK_SENTINEL)) {
			RAMCAST_LOG("\n[RAMCAST ERROR] Mem_Check(%s) found corruption!\n", label);
			RAMCAST_LOG("  At Address: %p\n", curr);
			RAMCAST_LOG("  Magic   : 0x%08X (Expected 0x%08X)\n", (unsigned int)curr->magic, (unsigned int)MEM_BLOCK_MAGIC);
			RAMCAST_LOG("  Sentinel: 0x%08X (Expected 0x%08X)\n", (unsigned int)curr->sentinel, (unsigned int)MEM_BLOCK_SENTINEL);
			RAMCAST_LOG("  Tag     : %d\n", curr->tag);
			RAMCAST_LOG("  Size    : %zu\n", curr->size);
			RAMCAST_ERROR(1, "Heap check failed.\n");
		}
		if (MEM_UNLIKELY(curr->prev != prev)) {
			 RAMCAST_LOG("\n[RAMCAST ERROR] Mem_Check(%s) Broken Linkage!\n", label);
			 RAMCAST_LOG("  At Address: %p\n", curr);
			 RAMCAST_LOG("  Curr->prev: %p\n", curr->prev);
			 RAMCAST_LOG("  Actual prev: %p\n", prev);
			 RAMCAST_ERROR(1, "Heap check failed.\n");
		}
		prev = curr;
		curr = curr->next;
	}
	Mem_VerifyCanaries(label);
	in_mem_check = 0;
}
