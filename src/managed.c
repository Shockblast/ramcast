#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include "ramcast_internal.h"

/* Internal helper for Tagged Allocation */
static MEM_ATTR_HOT void *Mem_AllocTaggedInternal(size_t size, int tag) {
	if (MEM_UNLIKELY(!mem_pool)) Mem_Init();
	
	/* Check heap integrity before allocation */
	Mem_Check("Alloc_Pre");

	if (size < SH4_CACHE_LINE) size = SH4_CACHE_LINE;
	
#if MEM_CANARY_ENABLED
	size += MEM_CANARY_SIZE;
#endif
	
	if (size > (size_t)-(int)SH4_CACHE_LINE) {
		RAMCAST_LOG("Mem_Alloc: Size %u too big!\n", (unsigned int)size);
		return NULL;
	}

	size = ALIGN_32(size);
	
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
		RAMCAST_LOG("Mem_Alloc: Out of Managed memory! Req: %u, Tag: %d\n", (unsigned int)size, tag);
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
	memset(ptr, 0, best->size);

#if MEM_CANARY_ENABLED
	*(uint32_t *)((uint8_t *)ptr + best->size - MEM_CANARY_SIZE) = MEM_CANARY_VALUE;
#endif
	
	return ptr;
}

/* Public API Implementation */

MEM_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag) {
	return Mem_AllocTaggedInternal(size, tag);
}

MEM_ATTR_MALLOC void *Mem_Alloc(size_t size) {
	return Mem_AllocTaggedInternal(size, RC_TAG_NONE);
}

MEM_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size) {
	size_t total = n * size;
	void *ptr = Mem_Alloc(total);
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
	if (block->magic != MEM_BLOCK_MAGIC) return NULL;

	if (block->size >= size) return ptr;

	void *new_ptr = Mem_Alloc(size);
	if (!new_ptr) return NULL;

	Mem_Copy(new_ptr, ptr, block->size);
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

void MEM_ATTR_HOT Mem_Free(void *ptr) {
	if (MEM_UNLIKELY(!ptr)) return;

	/* Sanity: Must be cache-line aligned */
	if (MEM_UNLIKELY(((uintptr_t)ptr % SH4_CACHE_LINE) != 0)) return;

	Mem_Check("Free_Pre");

	mem_block_t *block = (mem_block_t *)ptr - 1;
	/* Prefetch block metadata */
	ram_pref(block);

	if (MEM_UNLIKELY(block->magic != MEM_BLOCK_MAGIC)) {
		RAMCAST_LOG("Mem_Free: Corrupt magic at %p!\n", ptr);
		return;
	}

#if MEM_CANARY_ENABLED
	uint32_t canary = *(uint32_t *)((uint8_t *)ptr + block->size - MEM_CANARY_SIZE);
	if (MEM_UNLIKELY(canary != MEM_CANARY_VALUE)) {
		RAMCAST_ERROR(1, "CANARY DEAD at %p! Overflow in Tag %d\n", ptr, block->tag);
	}
#endif

	if (MEM_UNLIKELY(block->free)) return;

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

	Mem_Check("Free_Post");
}

void Mem_FreeTag(int tag) {
	if (tag == RC_TAG_NONE) return;
	int freed_count = 0;
	mem_block_t *curr = fast_head;
	while (curr) {
		if (!curr->free && curr->tag == tag) {
			Mem_Free(curr + 1);
			freed_count++;
			curr = fast_head; 
			continue;
		}
		curr = curr->next;
	}
	if (freed_count > 0) {
		RAMCAST_LOG("Mem_FreeTag(%d): Freed %d blocks\n", tag, freed_count);
	}
}

size_t Mem_GetUsedByTag(int tag) {
	size_t total = 0;
	mem_block_t *curr = fast_head;
	while (curr) {
		if (!curr->free && curr->tag == tag) total += curr->size;
		curr = curr->next;
	}
	return total;
}

/* Canary Verification */
MEM_ATTR_COLD int Mem_VerifyCanaries(const char *label) {
	int dead_count = 0;
	mem_block_t *block = fast_head;
	while(block) {
		if (!block->free && block->size >= MEM_CANARY_SIZE) {
			uint8_t *data = (uint8_t *)(block + 1);
			uint32_t canary = *(uint32_t *)(data + block->size - MEM_CANARY_SIZE);
			if (canary != MEM_CANARY_VALUE) {
				RAMCAST_LOG("[%s] CANARY DEAD at %p (Tag: %d)\n", label, data, block->tag);
				dead_count++;
			}
		}
		block = block->next;
	}
	return dead_count;
}
