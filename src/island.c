#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include "ramcast_internal.h"

MEM_ATTR_COLD mem_island_t Mem_CreateIsland(const char *name, size_t size, int tag, mem_type_t type) {
	RAMCAST_LOCK();
	if (MEM_UNLIKELY(!mem_pool)) Mem_Init(0);

	/* Align size to 32 bytes */
	size = MEM_ALIGN_32(size);

	/* Calculate total overhead: [Header] [Padding] [GuardStart] [Data] [GuardEnd] */
	size_t header_size = MEM_ALIGN_32(sizeof(struct mem_island_s));
	size_t total_needed = header_size + (ISLAND_GUARD_SIZE * 2) + size;

	/* Safety Check */
	if (MEM_UNLIKELY(mem_current_floor + total_needed > mem_pool + mem_pool_total)) {
		RAMCAST_LOG("[RAMCAST ERROR] OOM creating Sequential Island (Tag %d, Size %zu)\n", tag, size);
		RAMCAST_UNLOCK();
		return NULL;
	}

	struct mem_island_s *island = (struct mem_island_s *)mem_current_floor;
	memset(island, 0, header_size);

	island->base = mem_current_floor + header_size + ISLAND_GUARD_SIZE;
	island->size = size;
	island->used = 0;
	island->tag = tag;
	island->strategy = MEM_STRATEGY_LINEAR;
	island->type = type;
	island->magic = MEM_ISLAND_MAGIC;
	
	if (name) {
		snprintf(island->name, sizeof(island->name), "%s", name);
	}
	/* Write guard patterns */
	mem_write_guards((uint32_t *)(island->base - ISLAND_GUARD_SIZE), ISLAND_GUARD_SIZE / 4);
	mem_write_guards((uint32_t *)(island->base + size), ISLAND_GUARD_SIZE / 4);

	/* Advance floor */
	mem_current_floor += total_needed;

	/* Link to chain (FIFO) */
	island->next = NULL;
	if (!island_head) {
		island_head = island;
	} else {
		island_tail->next = island;
	}
	island_tail = island;

	RAMCAST_UNLOCK();
	return island;
}

MEM_ATTR_HOT void *Mem_IslandAlloc(mem_island_t island, size_t size) {
	RAMCAST_LOCK();
	if (MEM_UNLIKELY(!island || island->magic != MEM_ISLAND_MAGIC)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Prefetch the island structure itself */
	MEM_PREFETCH_ISLAND(island);

	/* Apply 32-byte alignment for SH-4 cache lines */
	size = MEM_ALIGN_32(size);

	/* Size check */
	if (MEM_UNLIKELY(island->used + size > island->size)) {
		/* Attempt fallback if configured */
		if (island->fallback) {
			RAMCAST_LOG("[RAMCAST WARN] '%s' Full! Falling back to '%s'\n", island->name, island->fallback->name);
			return Mem_IslandAlloc(island->fallback, size);
		}

		RAMCAST_LOG("[RAMCAST ERROR] Island '%s' (Tag %d) is FULL! (%zu/%zu bytes used)\n", 
				   island->name, island->tag, island->used, island->size);
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Prefetch the target allocation address */
	MEM_PREFETCH_ALLOC_TARGET(island);

	void *ptr = island->base + island->used;
	island->used += size;

	RAMCAST_UNLOCK();
	return ptr;
}

void Mem_SetFallback(mem_island_t primary, mem_island_t fallback) {
	if (primary) primary->fallback = fallback;
}

MEM_ATTR_HOT void Mem_ClearIsland(mem_island_t island) {
	if (MEM_UNLIKELY(!island || island->magic != MEM_ISLAND_MAGIC)) return;
	
	/* Verify guards before clearing (safety check) */
	if (!mem_check_guards((uint32_t *)(island->base - ISLAND_GUARD_SIZE), ISLAND_GUARD_SIZE / 4) ||
		!mem_check_guards((uint32_t *)(island->base + island->size), ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' guards corrupted before clear!\n", island->name);
	}

	island->used = 0;
	/* Also reset fallback? No, keep the link. */
}


MEM_ATTR_HOT void Mem_EraseIsland(mem_island_t island) {
	if (MEM_UNLIKELY(!island || island->magic != MEM_ISLAND_MAGIC)) return;

	/* Verify guards before erasing */
	Mem_CheckGuards(island);

	/* Physically wipe memory using fast SQ */
	Mem_ZeroSQ(island->base, island->size);

	/* Reset pointer */
	island->used = 0;
}

void Mem_DestroyIsland(mem_island_t island) {
	if (!island || island->magic != MEM_ISLAND_MAGIC) return;

	RAMCAST_LOCK();

	/* Find previous island in the linked list */
	struct mem_island_s *prev = NULL;
	struct mem_island_s *curr = island_head;
	while (curr && curr != island) {
		prev = curr;
		curr = curr->next;
	}
	if (!curr) {
		RAMCAST_UNLOCK();
		return;
	}

	/* Unlink from list */
	if (prev)
		prev->next = island->next;
	else
		island_head = island->next;

	if (island_tail == island)
		island_tail = prev;

	/* Reclaim sequential memory if this is the last island */
	size_t header_size = MEM_ALIGN_32(sizeof(struct mem_island_s));
	size_t total_footprint = header_size + (ISLAND_GUARD_SIZE * 2) + island->size;
	if ((uint8_t *)island + total_footprint == mem_current_floor)
		mem_current_floor = (uint8_t *)island;

	island->magic = 0;
	RAMCAST_UNLOCK();
}

MEM_ATTR_HOT mem_island_t find_island_by_tag(int tag) {
	RAMCAST_LOCK();
	struct mem_island_s *curr = island_head;
	while (curr) {
		/* Prefetch next island in chain */
		if (curr->next) ram_pref(curr->next);
		
		if (curr->tag == tag && curr->magic == MEM_ISLAND_MAGIC) {
			RAMCAST_UNLOCK();
			return curr;
		}
		curr = curr->next;
	}
	RAMCAST_UNLOCK();
	return NULL;
}

MEM_ATTR_HOT void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag) {
	mem_island_t primary = find_island_by_tag(primary_tag);
	void *ptr = NULL;

	if (primary) {
		/* Stage 1: Primary Island (Exact) */
		ptr = Mem_IslandAlloc(primary, size);
		if (ptr) return ptr;
	}

	/* Stage 2: Emergency (Fallback) */
	mem_island_t fallback = find_island_by_tag(fallback_tag);
	if (fallback) {
		ptr = Mem_IslandAlloc(fallback, size);
		if (ptr) {
			RAMCAST_LOG(
					"[RAMCAST WARNING] Island '%s' (Tag %d) flooded! Asset (%zu KB) pushed to Fallback Island.\n",
					primary ? primary->name : "NONE",
					primary_tag,
					size / 1024
			);

			return ptr;
		}
	}

	return NULL;
}

MEM_ATTR_COLD int Mem_CheckGuards(mem_island_t island) {
	if (MEM_UNLIKELY(!island || island->magic != MEM_ISLAND_MAGIC)) return 1;

	int ok = 1;

	/* Check Start Guard */
	if (!mem_check_guards((uint32_t *)(island->base - ISLAND_GUARD_SIZE), ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' (Tag %d) START GUARD CORRUPTED!\n", island->name, island->tag);
		ok = 0;
	}

	/* Check End Guard */
	if (!mem_check_guards((uint32_t *)(island->base + island->size), ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' (Tag %d) END GUARD CORRUPTED!\n", island->name, island->tag);
		ok = 0;
	}

	return ok;
}

MEM_ATTR_COLD int Mem_CheckAllGuards(void) {
	int corrupted_count = 0;
	struct mem_island_s *curr = island_head;

	while (curr) {
		if (!Mem_CheckGuards(curr)) {
			corrupted_count++;
		}
		curr = curr->next;
	}

	return corrupted_count;
}
