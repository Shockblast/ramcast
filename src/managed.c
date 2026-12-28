#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

/* Internal helper for Tagged Allocation */
static RAMCAST_ATTR_HOT void *Mem_AllocTaggedInternal(size_t size, int tag) {
	/* Auto-init BEFORE locking: Mem_Init initializes the Linux mutex,
	 * and re-initializing a mutex held by this thread is UB. */
	if (RAMCAST_UNLIKELY(!ramcast_pool)) {
		Mem_Init(&(MemConfig){0});
	}
	MANAGED_LOCK();
	if (RAMCAST_UNLIKELY(!ramcast_pool || !ramcast_fast_head)) {
		MANAGED_UNLOCK();
		return NULL;
	}
	
	if (size < RAMCAST_CACHE_LINE) size = RAMCAST_CACHE_LINE;

	/* Guard both the canary addition and the alignment rounding against
	 * size_t wrap before they happen. */
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - RAMCAST_CANARY_SIZE)) {
		RAMCAST_LOG("Mem_Alloc: Size %u too big!\n", (unsigned int)size);
		MANAGED_UNLOCK();
		return NULL;
	}
	if (ramcast_dbg_flags & RAMCAST_DBG_CANARY)
		size += RAMCAST_CANARY_SIZE;

	if (RAMCAST_UNLIKELY(size > (size_t)-1 - (RAMCAST_CACHE_LINE - 1))) {
		RAMCAST_LOG("Mem_Alloc: Size %u too big!\n", (unsigned int)size);
		MANAGED_UNLOCK();
		return NULL;
	}

	size = RAMCAST_ALIGN_32(size);
	
	/* Managed Allocator search (first-fit default; hybrid under
	 * RAMCAST_NEXT_FIT).
	 *
	 * First-fit from the head gives deterministic packing with a large
	 * contiguous tail, which long-running workloads tuned on small heaps
	 * (Makroncast DC: 2.5 MB managed heap under precache churn) depend on
	 * for transient allocs/realloc growths.
	 *
	 * RAMCAST_NEXT_FIT opts into a hybrid roving-cursor search:
	 *   - Requests > 16 KB: best-fit full scan (smallest sufficient
	 *     hole; large allocs are rare, so the scan cost is fine,
	 *     and tightest-fit preserves large contiguous space).
	 *   - Small requests: bounded next-fit from the cursor. Pass 1
	 *     looks at a 256-block window from the cursor, then 256 from
	 *     the head, and accepts only holes no larger than
	 *     max(4x request, 32 KB) so small allocations nibble small
	 *     holes instead of splitting the big ones. Pass 2 accepts any
	 *     sufficient block from the cursor with one wrap.
	 * This is faster on synthetic churn patterns but spreads allocations
	 * and fragments the tail. The cursor is revalidated here and adjusted
	 * on coalesce in ramcast_free_locked, because merging removes block
	 * headers. */
	ramcast_block_t *best = NULL;
#if defined(RAMCAST_NEXT_FIT)
	{
		ramcast_block_t *start = ramcast_fast_head;
		ramcast_block_t *cur = ramcast_alloc_cursor;
		if (cur && (uint8_t *)cur >= (uint8_t *)ramcast_fast_head &&
		    (uint8_t *)cur < ramcast_managed_heap_end &&
		    cur->magic == RAMCAST_BLOCK_MAGIC &&
		    (!cur->prev || cur->prev->next == cur) &&
		    (!cur->next || cur->next->prev == cur))
			start = cur;
		ramcast_alloc_cursor = start;

		if (size > RAMCAST_KB(16)) {
			/* Large request: best-fit over the whole heap. */
			size_t best_size = (size_t)-1;
			ramcast_block_t *curr = ramcast_fast_head;
			while (curr) {
				if (curr->next) ram_pref(curr->next);
				if (RAMCAST_UNLIKELY(curr->magic != RAMCAST_BLOCK_MAGIC)) {
					RAMCAST_ERROR(1, "Mem_Alloc: Heap Corruption at %p!\n", curr);
				}
				if (curr->free == 1 && curr->size >= size &&
				    curr->size < best_size) {
					best = curr;
					best_size = curr->size;
					if (best_size == size)
						break;
				}
				curr = curr->next;
			}
		} else {
			/* Small request: windowed next-fit (pass 1, size
			 * capped so big holes survive), then any-fit
			 * next-fit (pass 2). */
			size_t cap = size * 4;
			if (cap < RAMCAST_KB(32))
				cap = RAMCAST_KB(32);

			/* Pass 1 in two segments: 256 blocks forward from
			 * the cursor (no wrap — wrapping made same-slot
			 * churn ping-pong between head hole and tail
			 * remainder, 7.6 us/op measured), then 256 blocks
			 * from the head. The head segment keeps low
			 * capped holes filled (preserving the big tail
			 * remainder, which is what bounded fragmentation
			 * in the wrapping variant) and makes head-slot
			 * churn sticky. Pass 2 below accepts any fit. */
			for (int seg = 0; seg < 2 && !best; seg++) {
				if (seg == 1 && start == ramcast_fast_head)
					break; /* already covered */
				ramcast_block_t *curr = seg == 0 ? start : ramcast_fast_head;
				int window = 256;
				while (curr && window-- > 0) {
					if (curr->next) ram_pref(curr->next);
					if (RAMCAST_UNLIKELY(curr->magic != RAMCAST_BLOCK_MAGIC)) {
						RAMCAST_ERROR(1, "Mem_Alloc: Heap Corruption at %p!\n", curr);
					}
					if (curr->free == 1 && curr->size >= size &&
					    curr->size <= cap) {
						best = curr;
						break;
					}
					curr = curr->next;
				}
			}

			if (!best) {
				ramcast_block_t *curr = start;
				while (curr) {
					if (curr->next) ram_pref(curr->next);
					if (RAMCAST_UNLIKELY(curr->magic != RAMCAST_BLOCK_MAGIC)) {
						RAMCAST_ERROR(1, "Mem_Alloc: Heap Corruption at %p!\n", curr);
					}
					if (curr->free == 1 && curr->size >= size) {
						best = curr;
						break;
					}
					curr = curr->next ? curr->next : ramcast_fast_head;
					if (curr == start)
						break;
				}
			}
		}
	}
#else
	{
		ramcast_block_t *curr = ramcast_fast_head;
		while (curr) {
			/* Prefetch next block in managed heap */
			if (curr->next) ram_pref(curr->next);

			if (RAMCAST_UNLIKELY(curr->magic != RAMCAST_BLOCK_MAGIC)) {
				 RAMCAST_ERROR(1, "Mem_Alloc: Heap Corruption at %p!\n", curr);
			}

			if (curr->free == 1 && curr->size >= size) {
				best = curr;
				break;
			}
			curr = curr->next;
		}
	}
#endif

	if (RAMCAST_UNLIKELY(!best)) {
		/* Unlock before Mem_GetStats: do not depend on the lock
		 * being recursive for a diagnostic path. */
		size_t req = size;
		(void)req; /* only used by RAMCAST_LOG (compiled out when off) */
		MANAGED_UNLOCK();
		MemStats st;
		Mem_GetStats(&st);
		RAMCAST_LOG("Mem_Alloc: Out of Managed memory! Req: %u, Tag: %d (Pool used: %zu/%zu)\n",
		            (unsigned int)req, tag, st.total_used, ramcast_pool_total);
		return NULL;
	}

	/* Split block */
	if (best->size > (size + sizeof(ramcast_block_t) + RAMCAST_CACHE_LINE)) {
		ramcast_block_t *new_block = (ramcast_block_t *)((uint8_t *)(best + 1) + size);
		
		new_block->size = best->size - size - sizeof(ramcast_block_t);
		new_block->next = best->next;
		new_block->prev = best;
		new_block->free = 1;
		new_block->tag = RC_TAG_NONE;
		new_block->magic = RAMCAST_BLOCK_MAGIC;
		new_block->sentinel = RAMCAST_BLOCK_SENTINEL;

		if (best->next) {
			best->next->prev = new_block;
		}
		best->next = new_block;
		best->size = size;
	}

#if defined(RAMCAST_NEXT_FIT)
	/* Resume the next search just past this block (wrap at the end). */
	ramcast_alloc_cursor = best->next ? best->next : ramcast_fast_head;
#endif

	best->free = 0;
	best->tag = tag;
	
	void *ptr = (void *)(best + 1);

	ramcast_debug_fill_init(ptr, best->size);
	ramcast_debug_canary_set(ptr, best->size);
	ramcast_debug_track_alloc(ptr, best->size, tag, __FILE__, __LINE__);

	/* Must release the recursive lock on every success path too: on DC
	 * RAMCAST_LOCK masks IRQs and bumps the global depth, so a missing
	 * unlock leaves the calling thread with IRQs disabled and breaks the
	 * allocator lock for every other thread (music I/O thread, etc.). */
	MANAGED_UNLOCK();

	return ptr;
}

/* Public API Implementation */

RAMCAST_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag) {
	/* 1. Specialized Islands have priority (O(1) allocation) */
	if (tag != RC_TAG_NONE) {
		ramcast_island_t island = ramcast_find_island_by_tag(tag);

		if (island) {
			void *ptr = Mem_IslandAlloc(island, size);
			if (ptr) {
				RAMCAST_LOG("Mem_Alloc: Tag %d allocated %zu bytes from ISLAND %p -> %p\n", tag, size, island, ptr);
				return ptr;
			}
			
			/* Fallback to managed heap if island is full (if desired) */
			RAMCAST_LOG("[RAMCAST WARN] Island %d unavailable (full or locked), falling back to Managed Heap.\n", tag);
		}
	}

	/* 2. Standard Managed Heap allocation */
	return Mem_AllocTaggedInternal(size, tag);
}

void *ramcast_managed_alloc(size_t size, int tag) {
	return Mem_AllocTaggedInternal(size, tag);
}

RAMCAST_ATTR_MALLOC void *Mem_Alloc(size_t size) {
	return Mem_AllocTaggedInternal(size, RC_TAG_NONE);
}

RAMCAST_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size) {
	if (n != 0 && size > (size_t)-1 / n)
		return NULL;
	size_t total = n * size;
	void *ptr = Mem_AllocTagged(total, RC_TAG_NONE);
	if (ptr) Mem_Set(ptr, 0, total);
	return ptr;
}

RAMCAST_ATTR_MALLOC void *Mem_CallocTagged(size_t n, size_t size, int tag) {
	if (n != 0 && size > (size_t)-1 / n)
		return NULL;
	size_t total = n * size;
	void *ptr = Mem_AllocTagged(total, tag);
	if (ptr) Mem_Set(ptr, 0, total);
	return ptr;
}

void *Mem_Realloc(void *ptr, size_t size) {
	if (!ptr) return Mem_Alloc(size);
	if (size == 0) {
		Mem_Free(ptr);
		return NULL;
	}
	if (RAMCAST_UNLIKELY(!ramcast_pool))
		return NULL;
	if (RAMCAST_UNLIKELY(size > (size_t)-1 - RAMCAST_CANARY_SIZE - (RAMCAST_CACHE_LINE - 1))) {
		RAMCAST_LOG("Mem_Realloc: Size %zu too big!\n", size);
		return NULL;
	}

	MANAGED_LOCK();
	if (RAMCAST_UNLIKELY(!ramcast_fast_head)) {
		MANAGED_UNLOCK();
		return NULL;
	}

	/* Never dereference ptr-32 until the pointer is proven to be a
	 * managed-heap block start. Foreign pointers (libc malloc, mmap,
	 * stack) may have no readable memory at ptr-32, and island
	 * pointers have user data there which must not be read as a
	 * block header. */
	if (RAMCAST_UNLIKELY(!Mem_IsManaged(ptr) ||
	                     ((uintptr_t)ptr & (RAMCAST_CACHE_LINE - 1)))) {
		struct ramcast_island_s *isl = ramcast_island_head;
		while (isl) {
			if (isl->magic == RAMCAST_ISLAND_MAGIC &&
			    (uint8_t *)ptr >= isl->base &&
			    (uint8_t *)ptr < isl->base + isl->used) {
				RAMCAST_LOG("Mem_Realloc: Island pointer %p (island '%s') cannot be "
				           "reallocated. Use managed heap for resizable allocations.\n",
				           ptr, isl->name);
				MANAGED_UNLOCK();
				return NULL;
			}
			isl = isl->next;
		}
		RAMCAST_LOG("Mem_Realloc: Pointer %p is not a managed block.\n", ptr);
		MANAGED_UNLOCK();
		return NULL;
	}

	ramcast_block_t *block = (ramcast_block_t *)((uint8_t *)ptr - sizeof(ramcast_block_t));
	if (RAMCAST_UNLIKELY(block->magic != RAMCAST_BLOCK_MAGIC)) {
		RAMCAST_LOG("Mem_Realloc: Corrupt magic at %p!\n", ptr);
		MANAGED_UNLOCK();
		return NULL;
	}
	if (RAMCAST_UNLIKELY(block->free)) {
		RAMCAST_LOG("Mem_Realloc: Pointer %p was already freed.\n", ptr);
		MANAGED_UNLOCK();
		return NULL;
	}

	/* block->size includes the trailing debug canary (when
	 * RAMCAST_DBG_CANARY is enabled), so the usable data space is
	 * block->size - canary. */
	size_t canary = (ramcast_dbg_flags & RAMCAST_DBG_CANARY) ?
	                RAMCAST_CANARY_SIZE : 0;
	if (RAMCAST_UNLIKELY(block->size < canary)) {
		MANAGED_UNLOCK();
		return NULL;
	}
	size_t old_usable = block->size - canary;
	size_t req = size < RAMCAST_CACHE_LINE ? RAMCAST_CACHE_LINE : size;
	size_t need = RAMCAST_ALIGN_32(req + canary);

	/* Shrink or same size: keep the block and split a large tail. */
	if (block->size >= need) {
		if (block->size > need + sizeof(ramcast_block_t) + RAMCAST_CACHE_LINE) {
			ramcast_block_t *tail = (ramcast_block_t *)((uint8_t *)(block + 1) + need);
			tail->size = block->size - need - sizeof(ramcast_block_t);
			tail->next = block->next;
			tail->prev = block;
			tail->free = 1;
			tail->tag = RC_TAG_NONE;
			tail->magic = RAMCAST_BLOCK_MAGIC;
			tail->sentinel = RAMCAST_BLOCK_SENTINEL;
			if (tail->next)
				tail->next->prev = tail;
			block->next = tail;
			block->size = need;
			ramcast_debug_fill_dead((uint8_t *)(tail + 1), tail->size);
			ramcast_debug_canary_set(ptr, block->size);
			ramcast_debug_track_resize(ptr, block->size);
		}
		MANAGED_UNLOCK();
		return ptr;
	}

	/* Grow in place when the next block is free. */
	if (block->next && block->next->free == 1) {
		size_t combined = block->size + sizeof(ramcast_block_t) + block->next->size;
		if (combined >= need) {
			ramcast_block_t *old_next = block->next;
			block->size = combined;
			block->next = old_next->next;
			if (block->next)
				block->next->prev = block;
#if defined(RAMCAST_NEXT_FIT)
			if (ramcast_alloc_cursor == old_next)
				ramcast_alloc_cursor = block;
#endif
			if (block->size > need + sizeof(ramcast_block_t) + RAMCAST_CACHE_LINE) {
				ramcast_block_t *tail = (ramcast_block_t *)((uint8_t *)(block + 1) + need);
				tail->size = block->size - need - sizeof(ramcast_block_t);
				tail->next = block->next;
				tail->prev = block;
				tail->free = 1;
				tail->tag = RC_TAG_NONE;
				tail->magic = RAMCAST_BLOCK_MAGIC;
				tail->sentinel = RAMCAST_BLOCK_SENTINEL;
				if (tail->next)
					tail->next->prev = tail;
				block->next = tail;
				block->size = need;
				ramcast_debug_fill_dead((uint8_t *)(tail + 1), tail->size);
			}
			if (size > old_usable)
				Mem_Zero((uint8_t *)ptr + old_usable, size - old_usable);
			ramcast_debug_canary_set(ptr, block->size);
			ramcast_debug_track_resize(ptr, block->size);
			MANAGED_UNLOCK();
			return ptr;
		}
	}

	int tag = block->tag;
	void *new_ptr = ramcast_managed_alloc(size, tag);
	if (!new_ptr) {
		MANAGED_UNLOCK();
		return NULL;
	}

	/* Copy only the usable bytes of the old block (skip the trailing
	 * canary) and zero the remainder of the new block. */
	if (old_usable > 0)
		Mem_Copy(new_ptr, ptr, old_usable);
	if (size > old_usable) {
		Mem_Zero((uint8_t *)new_ptr + old_usable, size - old_usable);
	}
	ramcast_free_locked(ptr, true);
	MANAGED_UNLOCK();
	return new_ptr;
}

RAMCAST_ATTR_MALLOC char *Mem_StrDupTagged(const char *str, int tag) {
	if (!str) return NULL;
	size_t len = strlen(str) + 1;
	char *new_str = (char *)Mem_AllocTagged(len, tag);
	if (new_str) Mem_Copy(new_str, str, len);
	return new_str;
}

RAMCAST_ATTR_MALLOC char *Mem_StrDup(const char *str) {
	return Mem_StrDupTagged(str, RC_TAG_NONE);
}

bool ramcast_free_locked(void *ptr, bool poison) {
	/* Sanity check: is this even in the managed heap? */
	/* (Island allocations are NOT freed via Mem_Free) */
	if (RAMCAST_UNLIKELY(!ramcast_fast_head || !ramcast_managed_heap_end)) return false;
	if ((uint8_t *)ptr < (uint8_t *)ramcast_fast_head || (uint8_t *)ptr >= ramcast_managed_heap_end) {
		RAMCAST_LOG("Mem_Free: Pointer %p is OUTSIDE managed heap [%p - %p]\n", 
		            ptr, ramcast_fast_head, (void *)ramcast_managed_heap_end);
		return false;
	}

	/* Sanity: Must be cache-line aligned */
	if (RAMCAST_UNLIKELY(((uintptr_t)ptr % RAMCAST_CACHE_LINE) != 0)) {
		RAMCAST_LOG("Mem_Free: Pointer %p is NOT 32-byte aligned!\n", ptr);
		return false;
	}

	ramcast_block_t *block = (ramcast_block_t *)ptr - 1;
	/* Prefetch block metadata */
	ram_pref(block);

	if (RAMCAST_UNLIKELY(block->magic != RAMCAST_BLOCK_MAGIC)) {
		RAMCAST_LOG("Mem_Free: Corrupt magic at %p!\n", ptr);
		return false;
	}

	if (RAMCAST_UNLIKELY(block->free != 0)) {
		/* free == 1: already freed; free == 2: being wiped by
		 * Mem_EraseTag and not reusable/freeable until it finishes.
		 * Check this before the canary: a freed block was poisoned,
		 * so re-verifying its canary would misreport a double free as
		 * a buffer overflow. */
		return false;
	}

	ramcast_debug_canary_verify(ptr, block->size);
	ramcast_debug_track_free(ptr);
	if (poison) {
		size_t canary = (ramcast_dbg_flags & RAMCAST_DBG_CANARY) ?
		                RAMCAST_CANARY_SIZE : 0;
		size_t fill_size = block->size >= canary ? block->size - canary
		                                         : block->size;
		ramcast_debug_fill_dead(ptr, fill_size);
	}

	block->free = 1;
	block->tag = RC_TAG_NONE;

	/* Coalesce only with blocks in the normal free state (1), never with
	 * a block currently being wiped by Mem_EraseTag (state 2). */
	if (block->next && block->next->free == 1) {
#if defined(RAMCAST_NEXT_FIT)
		/* The next header disappears into this block. */
		if (ramcast_alloc_cursor == block->next)
			ramcast_alloc_cursor = block;
#endif
		block->size += sizeof(ramcast_block_t) + block->next->size;
		block->next = block->next->next;
		if (block->next) block->next->prev = block;
	}
	if (block->prev && block->prev->free == 1) {
#if defined(RAMCAST_NEXT_FIT)
		/* This header disappears into prev. */
		if (ramcast_alloc_cursor == block)
			ramcast_alloc_cursor = block->prev;
#endif
		block->prev->size += sizeof(ramcast_block_t) + block->size;
		block->prev->next = block->next;
		if (block->next) block->next->prev = block->prev;
	}
	return true;
}

void RAMCAST_ATTR_HOT Mem_Free(void *ptr) {
	if (RAMCAST_UNLIKELY(!ptr || !ramcast_pool)) return;
	MANAGED_LOCK();
	ramcast_free_locked(ptr, true);
	MANAGED_UNLOCK();
}

size_t Mem_BlockSize(void *ptr) {
	if (!ptr || !ramcast_pool) return 0;

	MANAGED_LOCK();
	/* Only managed block starts have a readable header at ptr-32.
	 * Foreign/island pointers must not be dereferenced. */
	if (!Mem_IsManaged(ptr) ||
	    ((uintptr_t)ptr & (RAMCAST_CACHE_LINE - 1))) {
		MANAGED_UNLOCK();
		return 0;
	}

	/* Managed heap blocks have size in the header */
	ramcast_block_t *block = (ramcast_block_t *)((uint8_t *)ptr - sizeof(ramcast_block_t));
	size_t result = 0;
	if (block->magic == RAMCAST_BLOCK_MAGIC && !block->free) {
		/* block->size includes the trailing debug canary; return the
		 * usable size, matching the documented contract
		 * ("Returns usable size of a managed heap block"). */
		size_t canary = (ramcast_dbg_flags & RAMCAST_DBG_CANARY) ?
		                RAMCAST_CANARY_SIZE : 0;
		result = block->size >= canary ? block->size - canary : 0;
	}
	MANAGED_UNLOCK();

	/* Island pointers: unknown size (bump allocator stores no per-block metadata) */
	return result;
}

void Mem_FreeTag(int tag) {
	if (tag == RC_TAG_NONE || !ramcast_pool) return;

	MANAGED_LOCK();

	/* 1. Clear ALL islands with this tag (bump memory is reclaimed
	 * instantly). No early return: heap blocks with the same tag
	 * (e.g. fallback allocations) must still be freed below. */
	struct ramcast_island_s *isl_c = ramcast_island_head;
	while (isl_c) {
		if (isl_c->magic == RAMCAST_ISLAND_MAGIC && isl_c->tag == tag)
			Mem_ClearIsland(isl_c);
		isl_c = isl_c->next;
	}

	/* 2. Clean Managed Heap blocks with this tag — collect then free (avoids O(n²)).
	 *    Loop in batches of RAMCAST_FREETAG_MAX_BATCH to handle all blocks. */
	int freed_count = 0;

	while (1)
	{
		void *ptrs[RAMCAST_FREETAG_MAX_BATCH];
		int count = 0;

		ramcast_block_t *curr = ramcast_fast_head;
		while (curr && count < RAMCAST_FREETAG_MAX_BATCH) {
			if ((uint8_t *)curr < (uint8_t *)ramcast_pool || (uint8_t *)curr >= (uint8_t *)ramcast_pool + ramcast_pool_total) {
				RAMCAST_LOG("[RAMCAST FATAL] Heap link corrupted! curr=%p outside pool\n", (void*)curr);
				MANAGED_UNLOCK();
				return;
			}
			if (curr->magic != RAMCAST_BLOCK_MAGIC) {
				RAMCAST_ERROR(1, "Mem_FreeTag: Heap corruption at %p!\n", curr);
			}
			if (!curr->free && curr->tag == tag)
				ptrs[count++] = curr + 1;
			curr = curr->next;
		}

		if (count == 0)
			break;

		for (int i = 0; i < count; i++) {
			if (ramcast_free_locked(ptrs[i], true))
				freed_count++;
		}
	}

	if (freed_count > 0)
		RAMCAST_LOG("Mem_FreeTag(%d): Freed %d blocks from Managed Heap\n", tag, freed_count);

	MANAGED_UNLOCK();
}
/* Canary Verification */
RAMCAST_ATTR_COLD int Mem_VerifyCanaries(const char *label) {
	(void)label;
	int dead_count = 0;
	if (!(ramcast_dbg_flags & RAMCAST_DBG_CANARY)) return 0;
	RAMCAST_LOCK();
	ramcast_block_t *block = ramcast_fast_head;
	while(block) {
		if (!block->free && block->size >= RAMCAST_CANARY_SIZE) {
			uint8_t *data = (uint8_t *)(block + 1);
			uint32_t canary = *(uint32_t *)(data + block->size - RAMCAST_CANARY_SIZE);
			if (canary != RAMCAST_CANARY_VALUE) {
				RAMCAST_LOG("[%s] CANARY DEAD at %p (Tag: %d). Found 0x%08X, Expected 0x%08X\n", 
					label, data, block->tag, (unsigned int)canary, (unsigned int)RAMCAST_CANARY_VALUE);
				dead_count++;
			}
		}
		block = block->next;
	}

	/* STATIC buffers live inside islands, not the managed heap. Scan the
	 * valid ones so Mem_VerifyCanaries/Mem_DebugCanaryReport cover all
	 * debug canaries, not just managed allocations. */
	for (struct ramcast_island_s *isl = ramcast_island_head; isl; isl = isl->next) {
		if (isl->magic != RAMCAST_ISLAND_MAGIC)
			continue;
		for (ramcast_buffer_t buf = isl->buffer_head; buf; buf = buf->next) {
			if (buf->magic != RAMCAST_BUFFER_MAGIC ||
			    buf->type != RAMCAST_BUF_STATIC ||
			    buf->island != isl ||
			    buf->epoch != isl->epoch ||
			    buf->capacity < RAMCAST_CANARY_SIZE)
				continue;
			uint8_t *data = buf->data;
			uint32_t canary = *(uint32_t *)(data + buf->capacity - RAMCAST_CANARY_SIZE);
			if (canary != RAMCAST_CANARY_VALUE) {
				RAMCAST_LOG("[%s] STATIC BUFFER CANARY DEAD at %p (island '%s', buffer '%s'). Found 0x%08X, Expected 0x%08X\n",
					label, (void *)data, isl->name, buf->name,
					(unsigned int)canary, (unsigned int)RAMCAST_CANARY_VALUE);
				dead_count++;
			}
		}
	}
	RAMCAST_UNLOCK();
	return dead_count;
}

