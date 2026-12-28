#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

RAMCAST_ATTR_COLD ramcast_island_t Mem_CreateIsland(const char *name, size_t size, int tag, ramcast_type_t type) {
	/* Auto-init before locking (Mem_Init initializes the Linux mutex). */
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(&(MemConfig){0});
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!ramcast_pool)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Align size to 32 bytes (guard against wrap before rounding). */
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - (RAMCAST_CACHE_LINE - 1))) {
		RAMCAST_LOG("[RAMCAST ERROR] OOM creating Sequential Island (Tag %d, Size %zu)\n", tag, size);
		RAMCAST_UNLOCK();
		return NULL;
	}
	size = RAMCAST_ALIGN_32(size);

	/* Calculate total overhead: [Header] [Padding] [GuardStart] [Data] [GuardEnd] */
	size_t header_size = RAMCAST_ALIGN_32(sizeof(struct ramcast_island_s));
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - header_size - (RAMCAST_ISLAND_GUARD_SIZE * 2))) {
		RAMCAST_LOG("[RAMCAST ERROR] OOM creating Sequential Island (Tag %d, Size %zu)\n", tag, size);
		RAMCAST_UNLOCK();
		return NULL;
	}
	size_t total_needed = header_size + (RAMCAST_ISLAND_GUARD_SIZE * 2) + size;

	/* Safety Check (subtraction form: no pointer overflow) */
	if (RAMCAST_UNLIKELY(total_needed > (size_t)((ramcast_pool + ramcast_pool_total) - ramcast_current_floor))) {
		RAMCAST_LOG("[RAMCAST ERROR] OOM creating Sequential Island (Tag %d, Size %zu)\n", tag, size);
		RAMCAST_UNLOCK();
		return NULL;
	}

	struct ramcast_island_s *island = (struct ramcast_island_s *)ramcast_current_floor;
	memset(island, 0, header_size);

	island->base = ramcast_current_floor + header_size + RAMCAST_ISLAND_GUARD_SIZE;
	island->size = size;
	island->used = 0;
	island->high = size;
	island->tag = tag;
	island->strategy = RAMCAST_STRATEGY_LINEAR;
	island->type = type;
	island->magic = RAMCAST_ISLAND_MAGIC;
	island->epoch = 1;
	island->buffer_mode = 0;
	island->locked = 0;
	island->buffer_head = NULL;
	island->buffer_tail = NULL;
	
	if (name) {
		snprintf(island->name, sizeof(island->name), "%s", name);
	}
	/* Write guard patterns */
	ramcast_write_guards((uint32_t *)(island->base - RAMCAST_ISLAND_GUARD_SIZE), RAMCAST_ISLAND_GUARD_SIZE / 4);
	ramcast_write_guards((uint32_t *)(island->base + size), RAMCAST_ISLAND_GUARD_SIZE / 4);
	ramcast_debug_guard_set((uint32_t *)(island->base - RAMCAST_ISLAND_GUARD_SIZE), RAMCAST_ISLAND_GUARD_SIZE / 4);
	ramcast_debug_guard_set((uint32_t *)(island->base + size), RAMCAST_ISLAND_GUARD_SIZE / 4);

	/* Advance floor */
	ramcast_current_floor += total_needed;

	/* Link to chain (FIFO) */
	island->next = NULL;
	if (!ramcast_island_head) {
		ramcast_island_head = island;
	} else {
		ramcast_island_tail->next = island;
	}
	ramcast_island_tail = island;

	RAMCAST_UNLOCK();
	return island;
}

RAMCAST_ATTR_HOT void *Mem_IslandAlloc(ramcast_island_t island, size_t size) {
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC)) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	if (RAMCAST_UNLIKELY(island->locked)) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_IslandAlloc: island '%s' is locked\n", island->name);
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Prefetch the island structure itself */
	RAMCAST_PREFETCH_ISLAND(island);

	/* Apply 32-byte alignment for SH-4 cache lines */
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - (RAMCAST_CACHE_LINE - 1))) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	size = RAMCAST_ALIGN_32(size);

	/* Size check (subtraction form avoids used + size overflow) */
	if (RAMCAST_UNLIKELY(island->used > island->high ||
	                     size > island->high - island->used)) {
		/* Attempt fallback if configured. Log while holding the lock,
		 * then unlock before recursing: the inner call takes the lock
		 * itself; returning it directly would leak one level
		 * (IRQ-off forever on DC). */
		if (island->fallback) {
			ramcast_island_t fb = island->fallback;
			RAMCAST_LOG("[RAMCAST WARN] '%s' Full! Falling back to '%s'\n", island->name, fb->name);
			RAMCAST_UNLOCK();
			return Mem_IslandAlloc(fb, size);
		}

		RAMCAST_LOG("[RAMCAST ERROR] Island '%s' (Tag %d) is FULL! (%zu/%zu bytes used)\n", 
				   island->name, island->tag, island->used, island->high);
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Prefetch the target allocation address */
	RAMCAST_PREFETCH_ALLOC_TARGET(island);

	void *ptr = island->base + island->used;
	island->used += size;

	RAMCAST_UNLOCK();
	return ptr;
}

/* Floyd-cycle-safe reachability: is `target` reachable from `start`
 * following fallback links? A fallback cycle fed back into
 * Mem_IslandAlloc would recurse forever, so reject creating one. */
static int island_chain_reaches(ramcast_island_t start, ramcast_island_t target) {
	if (!start || !target) return 0;
	ramcast_island_t slow = start, fast = start;
	while (fast && fast->fallback) {
		if (slow == target || fast == target || fast->fallback == target)
			return 1;
		slow = slow->fallback;
		fast = fast->fallback->fallback;
		if (fast && slow == fast) break; /* pre-existing cycle */
	}
	return slow == target || fast == target;
}

void Mem_SetFallback(ramcast_island_t primary, ramcast_island_t fallback) {
	if (!primary || primary->magic != RAMCAST_ISLAND_MAGIC) return;
	if (fallback && fallback->magic != RAMCAST_ISLAND_MAGIC) return;
	RAMCAST_LOCK();
	if (primary->magic != RAMCAST_ISLAND_MAGIC ||
	    (fallback && fallback->magic != RAMCAST_ISLAND_MAGIC)) {
		RAMCAST_UNLOCK();
		return;
	}
	if (primary->locked) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_SetFallback: island '%s' is locked; ignored.\n",
		            primary->name);
		RAMCAST_UNLOCK();
		return;
	}
	if (fallback == primary) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_SetFallback: self-fallback on '%s' ignored.\n", primary->name);
		RAMCAST_UNLOCK();
		return;
	}
	if (fallback && island_chain_reaches(fallback, primary)) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_SetFallback: '%s'->'%s' would create a cycle; ignored.\n",
		            primary->name, fallback->name);
		RAMCAST_UNLOCK();
		return;
	}
	primary->fallback = fallback;
	RAMCAST_UNLOCK();
}

ramcast_island_t Mem_FindIsland(const char *name) {
	struct ramcast_island_s *isl;
	if (!name || !name[0]) return NULL;
	RAMCAST_LOCK();
	for (isl = ramcast_island_head; isl; isl = isl->next) {
		if (isl->magic == RAMCAST_ISLAND_MAGIC &&
		    strncmp(isl->name, name, sizeof(isl->name)) == 0) {
			RAMCAST_UNLOCK();
			return isl;
		}
	}
	RAMCAST_UNLOCK();
	return NULL;
}

RAMCAST_ATTR_HOT void Mem_ClearIsland(ramcast_island_t island) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC)) return;
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(island->magic != RAMCAST_ISLAND_MAGIC)) {
		RAMCAST_UNLOCK();
		return;
	}
	if (RAMCAST_UNLIKELY(island->locked)) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_ClearIsland: island '%s' is locked\n", island->name);
		RAMCAST_UNLOCK();
		return;
	}

	/* Verify guards before clearing (safety check) */
	if (!ramcast_check_guards((uint32_t *)(island->base - RAMCAST_ISLAND_GUARD_SIZE), RAMCAST_ISLAND_GUARD_SIZE / 4) ||
		!ramcast_check_guards((uint32_t *)(island->base + island->size), RAMCAST_ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' guards corrupted before clear!\n", island->name);
	}
	ramcast_debug_guard_verify((uint32_t *)(island->base - RAMCAST_ISLAND_GUARD_SIZE),
	                           RAMCAST_ISLAND_GUARD_SIZE / 4, island->name, "START");
	ramcast_debug_guard_verify((uint32_t *)(island->base + island->size),
	                           RAMCAST_ISLAND_GUARD_SIZE / 4, island->name, "END");

	island->epoch++;
	island->used = 0;
	island->high = island->size;
	island->buffer_head = NULL;
	island->buffer_tail = NULL;
	Mem_RegionClear(island);
	RAMCAST_UNLOCK();
}


RAMCAST_ATTR_HOT void Mem_EraseIsland(ramcast_island_t island) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC)) return;

	/* Do not hold RAMCAST_LOCK across the long SQ wipe (would freeze
	 * interrupts/audio on Dreamcast). Snapshot the range, wipe, then
	 * reset the state once the wipe is done. */
	RAMCAST_LOCK();
	if (island->magic != RAMCAST_ISLAND_MAGIC) {
		RAMCAST_UNLOCK();
		return;
	}
	if (RAMCAST_UNLIKELY(island->locked)) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_EraseIsland: island '%s' is locked\n", island->name);
		RAMCAST_UNLOCK();
		return;
	}
	uint8_t *base = island->base;
	size_t size = island->size;
	RAMCAST_UNLOCK();

	/* Verify guards before erasing */
	Mem_CheckGuards(island);

	Mem_ZeroSQ(base, size);

	RAMCAST_LOCK();
	if (island->magic == RAMCAST_ISLAND_MAGIC &&
	    island->base == base && island->size == size) {
		island->epoch++;
		island->used = 0;
		island->high = island->size;
		island->buffer_head = NULL;
		island->buffer_tail = NULL;
		Mem_RegionClear(island);
	}
	RAMCAST_UNLOCK();
}

void Mem_DestroyIsland(ramcast_island_t island) {
	if (!island || island->magic != RAMCAST_ISLAND_MAGIC) return;

	RAMCAST_LOCK();
	if (island->magic != RAMCAST_ISLAND_MAGIC) {
		RAMCAST_UNLOCK();
		return;
	}
	if (island->locked) {
		RAMCAST_LOG("[RAMCAST WARN] Mem_DestroyIsland: island '%s' is locked; refusing.\n",
		            island->name);
		RAMCAST_UNLOCK();
		return;
	}

	/* The System island backs the managed heap (ramcast_fast_head).
	 * Destroying it would leave the heap pointing into reusable
	 * pool memory. Managed islands are for the allocator's lifetime. */
	if (island->strategy == RAMCAST_STRATEGY_MANAGED) {
		RAMCAST_LOG("[RAMCAST ERROR] Mem_DestroyIsland: '%s' is the managed-heap island; refusing.\n",
		            island->name);
		RAMCAST_UNLOCK();
		return;
	}

	/* Drop named regions anchored to this island and clear any fallback
	 * links from other islands so no dangling island pointer survives. */
	Mem_RegionClear(island);
	for (struct ramcast_island_s *cur = ramcast_island_head; cur; cur = cur->next) {
		if (cur != island && cur->fallback == island)
			cur->fallback = NULL;
	}

	/* Find previous island in the linked list */
	struct ramcast_island_s *prev = NULL;
	struct ramcast_island_s *curr = ramcast_island_head;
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
		ramcast_island_head = island->next;

	if (ramcast_island_tail == island)
		ramcast_island_tail = prev;

	/* Reclaim sequential memory if this is the last island */
	size_t header_size = RAMCAST_ALIGN_32(sizeof(struct ramcast_island_s));
	size_t total_footprint = header_size + (RAMCAST_ISLAND_GUARD_SIZE * 2) + island->size;
	if ((uint8_t *)island + total_footprint == ramcast_current_floor)
		ramcast_current_floor = (uint8_t *)island;

	island->magic = 0;
	RAMCAST_UNLOCK();
}

RAMCAST_ATTR_HOT ramcast_island_t ramcast_find_island_by_tag(int tag) {
	RAMCAST_LOCK();
	struct ramcast_island_s *curr = ramcast_island_head;
	while (curr) {
		/* Prefetch next island in chain */
		if (curr->next) ram_pref(curr->next);
		
		if (curr->tag == tag && curr->magic == RAMCAST_ISLAND_MAGIC) {
			RAMCAST_UNLOCK();
			return curr;
		}
		curr = curr->next;
	}
	RAMCAST_UNLOCK();
	return NULL;
}

RAMCAST_ATTR_HOT void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag) {
	ramcast_island_t primary = ramcast_find_island_by_tag(primary_tag);
	void *ptr = NULL;

	if (primary) {
		/* Stage 1: Primary Island (Exact) */
		ptr = Mem_IslandAlloc(primary, size);
		if (ptr) return ptr;
	}

	/* Stage 2: Emergency (Fallback) */
	ramcast_island_t fallback = ramcast_find_island_by_tag(fallback_tag);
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

RAMCAST_ATTR_HOT size_t Mem_IslandMark(ramcast_island_t island) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return 0;
	RAMCAST_LOCK();
	size_t used = (island->magic == RAMCAST_ISLAND_MAGIC) ? island->used : 0;
	RAMCAST_UNLOCK();
	return used;
}

RAMCAST_ATTR_HOT size_t Mem_IslandHighMark(ramcast_island_t island) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return 0;
	RAMCAST_LOCK();
	size_t high = (island->magic == RAMCAST_ISLAND_MAGIC) ? island->high : 0;
	RAMCAST_UNLOCK();
	return high;
}

RAMCAST_ATTR_HOT void *Mem_IslandAllocHigh(ramcast_island_t island, size_t size) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return NULL;
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - (RAMCAST_CACHE_LINE - 1)))
		return NULL;
	size = RAMCAST_ALIGN_32(size);

	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(island->magic != RAMCAST_ISLAND_MAGIC ||
	                     island->locked ||
	                     island->used > island->high ||
	                     size > island->high - island->used)) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	island->high -= size;
	void *ptr = island->base + island->high;
	RAMCAST_UNLOCK();
	return ptr;
}

RAMCAST_ATTR_HOT int Mem_IslandHighRelease(ramcast_island_t island, size_t mark) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return -1;
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(island->magic != RAMCAST_ISLAND_MAGIC ||
	                     island->locked ||
	                     mark > island->size ||
	                     mark < island->used ||
	                     mark < island->high ||
	                     (mark & (RAMCAST_CACHE_LINE - 1)) != 0)) {
		RAMCAST_UNLOCK();
		return -1;
	}
	if (mark > island->high) {
		if (ramcast_dbg_flags & RAMCAST_DBG_FILL) {
			memset(island->base + island->high, 0xDD,
			       mark - island->high);
		}
	}
	/* Deliberately do NOT touch used/epoch/buffer_head: this only
	 * releases the upper temporary range; named buffers from below
	 * remain valid. */
	island->high = mark;
	RAMCAST_UNLOCK();
	return 0;
}

RAMCAST_ATTR_HOT int Mem_IslandRelease(ramcast_island_t island, size_t mark) {
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return -1;
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(island->magic != RAMCAST_ISLAND_MAGIC ||
	                     island->locked ||
	                     mark > island->high ||
	                     (mark & (RAMCAST_CACHE_LINE - 1)) != 0)) {
		RAMCAST_UNLOCK();
		return -1;
	}
	/* Rewind-only in practice (Hunk FreeToLowMark). Growing via release
	 * is allowed up to `high` (never into active high-end temporaries);
	 * it exposes uninitialized memory, caller owns zeroing. Always bump
	 * epoch: buffer handles past mark are stale, same contract as
	 * Clear/Erase (conservative). */
	island->used = mark;
	island->epoch++; /* conservative: invalidates all buffer handles */
	island->buffer_head = NULL;
	island->buffer_tail = NULL;
	if (island->used == 0)
		island->buffer_mode = 0;
	Mem_RegionClear(island);
	RAMCAST_UNLOCK();
	return 0;
}

RAMCAST_ATTR_COLD int Mem_CheckGuards(ramcast_island_t island) {	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC)) return 1;

	int ok = 1;

	/* Check Start Guard */
	if (!ramcast_check_guards((uint32_t *)(island->base - RAMCAST_ISLAND_GUARD_SIZE), RAMCAST_ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' (Tag %d) START GUARD CORRUPTED!\n", island->name, island->tag);
		ok = 0;
	}

	/* Check End Guard */
	if (!ramcast_check_guards((uint32_t *)(island->base + island->size), RAMCAST_ISLAND_GUARD_SIZE / 4)) {
		RAMCAST_LOG("[RAMCAST CRITICAL] Island '%s' (Tag %d) END GUARD CORRUPTED!\n", island->name, island->tag);
		ok = 0;
	}

	return ok;
}

RAMCAST_ATTR_COLD int Mem_CheckAllGuards(void) {
	int corrupted_count = 0;
	RAMCAST_LOCK();
	struct ramcast_island_s *curr = ramcast_island_head;

	while (curr) {
		if (!Mem_CheckGuards(curr)) {
			corrupted_count++;
		}
		curr = curr->next;
	}
	RAMCAST_UNLOCK();

	return corrupted_count;
}
