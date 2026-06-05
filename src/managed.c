#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include "ramcast_internal.h"

/* Internal helper for Tagged Allocation */
static MEM_ATTR_HOT void *Mem_AllocTaggedInternal(size_t size, int tag) {
	MANAGED_LOCK();
	if (MEM_UNLIKELY(!mem_pool)) {
		Mem_Init(0);
	}
	
	/* Removed Mem_Check for performance in hot path */

	if (size < SH4_CACHE_LINE) size = SH4_CACHE_LINE;
	
#if MEM_CANARY_ENABLED
	size += MEM_CANARY_SIZE;
#endif
	
	if (size > (size_t)-(int)SH4_CACHE_LINE) {
		RAMCAST_LOG("Mem_Alloc: Size %u too big!\n", (unsigned int)size);
		return NULL;
	}

	size = MEM_ALIGN_32(size);
	
	/* Managed Allocator (First Fit) */
	mem_block_t *curr = fast_head;
	mem_block_t *best = NULL;
	
	while (curr) {
		/* Prefetch next block in managed heap */
		if (curr->next) ram_pref(curr->next);

		if (MEM_UNLIKELY(curr->magic != MEM_BLOCK_MAGIC)) {
			 RAMCAST_ERROR(1, "Mem_Alloc: Heap Corruption at %p!\n", curr);
		}

		if (curr->free && curr->size >= size) {
			best = curr;
			break; 
		}
		curr = curr->next;
	}

	if (MEM_UNLIKELY(!best)) {
		RAMCAST_LOG("Mem_Alloc: Out of Managed memory! Req: %u, Tag: %d (Pool used: %zu/%zu)\n", 
		            (unsigned int)size, tag, Mem_GetTotalUsed(), mem_pool_total);
		MANAGED_UNLOCK();
		return NULL;
	}

	/* Split block */
	if (best->size > (size + sizeof(mem_block_t) + SH4_CACHE_LINE)) {
		mem_block_t *new_block = (mem_block_t *)((uint8_t *)(best + 1) + size);
		
		new_block->size = best->size - size - sizeof(mem_block_t);
		new_block->next = best->next;
		new_block->prev = best;
		new_block->free = 1;
		new_block->tag = RC_TAG_NONE;
		new_block->magic = MEM_BLOCK_MAGIC;
		new_block->sentinel = MEM_BLOCK_SENTINEL;

		if (best->next) {
			best->next->prev = new_block;
		}
		best->next = new_block;
		best->size = size;
	}

	best->free = 0;
	best->tag = tag;
	
	void *ptr = (void *)(best + 1);

#if MEM_CANARY_ENABLED
	*(uint32_t *)((uint8_t *)ptr + best->size - MEM_CANARY_SIZE) = MEM_CANARY_VALUE;
#endif
	
	return ptr;
}

/* Public API Implementation */

MEM_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag) {
	/* 1. Specialized Islands have priority (O(1) allocation) */
	if (tag != RC_TAG_NONE) {
		mem_island_t island = find_island_by_tag(tag);

		if (island) {
			void *ptr = Mem_IslandAlloc(island, size);
			if (ptr) {
				RAMCAST_LOG("Mem_Alloc: Tag %d allocated %zu bytes from ISLAND %p -> %p\n", tag, size, island, ptr);
				return ptr;
			}
			
			/* Fallback to managed heap if island is full (if desired) */
			RAMCAST_LOG("[RAMCAST WARN] Island %d full, falling back to Managed Heap.\n", tag);
		}
	}

	/* 2. Standard Managed Heap allocation */
	return Mem_AllocTaggedInternal(size, tag);
}

MEM_ATTR_MALLOC void *Mem_Alloc(size_t size) {
	return Mem_AllocTaggedInternal(size, RC_TAG_NONE);
}

MEM_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size) {
	size_t total = n * size;
	void *ptr = Mem_AllocTagged(total, RC_TAG_NONE);
	if (ptr) Mem_Set(ptr, 0, total);
	return ptr;
}

MEM_ATTR_MALLOC void *Mem_Realloc(void *ptr, size_t size) {
	if (!ptr) return Mem_Alloc(size);
	if (size == 0) {
		Mem_Free(ptr);
		return NULL;
	}

	mem_block_t *block = (mem_block_t *)((uint8_t *)ptr - sizeof(mem_block_t));
	if (block->magic != MEM_BLOCK_MAGIC) {
		/* Not a managed heap block. Island bump allocators don't support
		 * individual realloc — the caller must allocate from the managed
		 * heap if realloc is needed. Log and return NULL; the old pointer
		 * remains valid for reading until the island is cleared. */
		struct mem_island_s *isl = island_head;
		while (isl) {
			if ((uint8_t *)ptr >= isl->base && (uint8_t *)ptr < isl->base + isl->used) {
				RAMCAST_LOG("Mem_Realloc: Island pointer %p (island '%s') cannot be "
				           "reallocated. Use managed heap for resizable allocations.\n",
				           ptr, isl->name);
				return NULL;
			}
			isl = isl->next;
		}
		return NULL;
	}

	if (block->size >= size) return ptr;

	void *new_ptr = Mem_AllocTagged(size, block->tag);
	if (!new_ptr) return NULL;

	Mem_Copy(new_ptr, ptr, block->size);
	if (size > block->size) {
		Mem_Zero((uint8_t *)new_ptr + block->size, size - block->size);
	}
	Mem_Free(ptr);
	return new_ptr;
}

MEM_ATTR_MALLOC char *Mem_StrDupTagged(const char *str, int tag) {
	if (!str) return NULL;
	size_t len = strlen(str) + 1;
	char *new_str = (char *)Mem_AllocTagged(len, tag);
	if (new_str) Mem_Copy(new_str, str, len);
	return new_str;
}

MEM_ATTR_MALLOC char *Mem_StrDup(const char *str) {
	return Mem_StrDupTagged(str, RC_TAG_NONE);
}

bool mem_free_locked(void *ptr) {
	/* Sanity check: is this even in the managed heap? */
	/* (Island allocations are NOT freed via Mem_Free) */
	if (MEM_UNLIKELY(!fast_head || !managed_heap_end)) return false;
	if ((uint8_t *)ptr < (uint8_t *)fast_head || (uint8_t *)ptr >= managed_heap_end) {
		RAMCAST_LOG("Mem_Free: Pointer %p is OUTSIDE managed heap [%p - %p]\n", 
		            ptr, fast_head, (void *)managed_heap_end);
		return false;
	}

	/* Sanity: Must be cache-line aligned */
	if (MEM_UNLIKELY(((uintptr_t)ptr % SH4_CACHE_LINE) != 0)) {
		RAMCAST_LOG("Mem_Free: Pointer %p is NOT 32-byte aligned!\n", ptr);
		return false;
	}

	/* Removed Mem_Check for performance in hot path */

	mem_block_t *block = (mem_block_t *)ptr - 1;
	/* Prefetch block metadata */
	ram_pref(block);

	if (MEM_UNLIKELY(block->magic != MEM_BLOCK_MAGIC)) {
		RAMCAST_LOG("Mem_Free: Corrupt magic at %p!\n", ptr);
		return false;
	}

#if MEM_CANARY_ENABLED
	uint32_t canary = *(uint32_t *)((uint8_t *)ptr + block->size - MEM_CANARY_SIZE);
	if (MEM_UNLIKELY(canary != MEM_CANARY_VALUE)) {
		RAMCAST_ERROR(1, "CANARY DEAD at %p! Overflow in Tag %d\n", ptr, block->tag);
	}
#endif

	if (MEM_UNLIKELY(block->free)) {
		return false;
	}

	block->free = 1;
	block->tag = RC_TAG_NONE;

	/* Coalesce */
	if (block->next && block->next->free) {
		block->size += sizeof(mem_block_t) + block->next->size;
		block->next = block->next->next;
		if (block->next) block->next->prev = block;
	}
	if (block->prev && block->prev->free) {
		block->prev->size += sizeof(mem_block_t) + block->size;
		block->prev->next = block->next;
		if (block->next) block->next->prev = block->prev;
	}
	return true;
}

void MEM_ATTR_HOT Mem_Free(void *ptr) {
	if (MEM_UNLIKELY(!ptr)) return;
	MANAGED_LOCK();
	mem_free_locked(ptr);
	MANAGED_UNLOCK();
}

size_t Mem_BlockSize(void *ptr) {
	if (!ptr) return 0;

	/* Managed heap blocks have size in the header */
	mem_block_t *block = (mem_block_t *)((uint8_t *)ptr - sizeof(mem_block_t));
	if (block->magic == MEM_BLOCK_MAGIC && !block->free) {
		return block->size;
	}

	/* Island pointers: unknown size (bump allocator stores no per-block metadata) */
	return 0;
}

void Mem_FreeTag(int tag) {
	if (tag == RC_TAG_NONE) return;
	
	/* Audit heap integrity before massive free operation on PC */
	#ifdef PLATFORM_PC
	Mem_Check("Mem_FreeTag Entry");
	#endif

	MANAGED_LOCK();

	/* 1. Check Specialized Islands FIRST */
	mem_island_t island = find_island_by_tag(tag);
	if (island) {
		Mem_ClearIsland(island);
		MANAGED_UNLOCK();
		return;
	}

	/* 2. Clean Managed Heap blocks with this tag — collect then free (avoids O(n²)) */
	int freed_count = 0;
	void *ptrs[MEM_FREETAG_MAX_BATCH];
	int count = 0;

	mem_block_t *curr = fast_head;
	while (curr && count < MEM_FREETAG_MAX_BATCH) {
		if ((uint8_t *)curr < (uint8_t *)mem_pool || (uint8_t *)curr >= (uint8_t *)mem_pool + mem_pool_total) {
			RAMCAST_LOG("[RAMCAST FATAL] Heap link corrupted! curr=%p outside pool\n", (void*)curr);
			MANAGED_UNLOCK();
			return;
		}
		if (curr->magic != MEM_BLOCK_MAGIC) {
			RAMCAST_ERROR(1, "Mem_FreeTag: Heap corruption at %p!\n", curr);
		}
		if (!curr->free && curr->tag == tag)
			ptrs[count++] = curr + 1;
		curr = curr->next;
	}

	for (int i = 0; i < count; i++) {
		if (mem_free_locked(ptrs[i]))
			freed_count++;
	}

	if (count >= MEM_FREETAG_MAX_BATCH)
		RAMCAST_LOG("[RAMCAST WARN] Mem_FreeTag(%d): hit batch limit (%d)\n", tag, MEM_FREETAG_MAX_BATCH);

	if (freed_count > 0)
		RAMCAST_LOG("Mem_FreeTag(%d): Freed %d blocks from Managed Heap\n", tag, freed_count);
	
	MANAGED_UNLOCK();
}

size_t Mem_GetUsedByTag(int tag) {
	size_t total = 0;

	/* 1. Check Islands */
	mem_island_t island = find_island_by_tag(tag);
	if (island) total += island->used;

	/* 2. Check Managed Heap */
	mem_block_t *curr = fast_head;
	while (curr) {
		if (!curr->free && curr->tag == tag) total += curr->size;
		curr = curr->next;
	}
	return total;
}

/* Canary Verification */
#if MEM_CANARY_ENABLED
MEM_ATTR_COLD int Mem_VerifyCanaries(const char *label) {
	int dead_count = 0;
	mem_block_t *block = fast_head;
	while(block) {
		if (!block->free && block->size >= MEM_CANARY_SIZE) {
			uint8_t *data = (uint8_t *)(block + 1);
			uint32_t canary = *(uint32_t *)(data + block->size - MEM_CANARY_SIZE);
			if (canary != MEM_CANARY_VALUE) {
				RAMCAST_LOG("[%s] CANARY DEAD at %p (Tag: %d). Found 0x%08X, Expected 0x%08X\n", 
					label, data, block->tag, (unsigned int)canary, (unsigned int)MEM_CANARY_VALUE);
				dead_count++;
			}
		}
		block = block->next;
	}
	return dead_count;
}
#endif

MEM_ATTR_COLD int Mem_AnalyzeFragmentation(size_t *out_largest, size_t *out_total) {
	if (!fast_head) return 0;

	size_t largest_free = 0;
	size_t total_free = 0;
	int free_blocks = 0;

	mem_block_t *curr = fast_head;
	while (curr) {
		if (curr->free) {
			free_blocks++;
			total_free += curr->size;
			if (curr->size > largest_free) {
				largest_free = curr->size;
			}
		}
		curr = curr->next;
	}

	if (out_largest) *out_largest = largest_free;
	if (out_total) *out_total = total_free;

	if (total_free == 0) return 0; /* Full but coherent */

	/* 
	 * Fragmentation Score = (1 - (LargestFree / TotalFree)) * 100
	 * 
	 * Example:
	 *  Total Free: 1MB. Largest Block: 1MB. Score = 0 (Perfect)
	 *  Total Free: 1MB. Largest Block: 100KB. Score = 90 (Bad)
	 */
	float ratio = (float)largest_free / (float)total_free;
	return (int)((1.0f - ratio) * 100.0f);
}
