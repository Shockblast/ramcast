#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include <ramcast/entity.h>
#include "ramcast_internal.h"

/* 
 * Entity Container Internal Structure
 */
typedef struct e_container_s {
	uint8_t *entity_data;      /* Raw data array */
	uint32_t *handle_to_index; /* Maps Handle Index -> Data Index */
	uint32_t *index_to_handle; /* Maps Data Index -> Handle Index */
	uint16_t *generations;    /* Counter to validate handles */
	
	uint32_t *free_handles;    /* Stack of available lookup slots */
	uint32_t free_stack_top;
	
	uint32_t count;            /* Currently active entities */
	uint32_t capacity;         /* Max capacity */
	size_t entity_size;        /* Bytes per entity */
	
	mem_island_t island;       /* Underlying memory island */
} e_container_struct_t;

#define HANDLE_INDEX(h) ((h) >> ENTITY_HANDLE_SHIFT)
#define HANDLE_GEN(h)   ((h) & ENTITY_GEN_MASK)
#define MAKE_HANDLE(idx, gen) (((uint32_t)(idx) << ENTITY_HANDLE_SHIFT) | ((gen) & ENTITY_GEN_MASK))

e_container_t E_ContainerInit(const e_config_t *config) {
	if (!config || config->max_entities == 0 || config->entity_size == 0) return NULL;

	/* Calculate total memory needed */
	size_t data_size = config->max_entities * MEM_ALIGN_32(config->entity_size);
	size_t lookup_size = config->max_entities * sizeof(uint32_t) * ENTITY_LOOKUP_TABLE_COUNT;
	size_t gen_size = config->max_entities * sizeof(uint16_t);
	size_t total_mem = data_size + lookup_size + gen_size + sizeof(e_container_struct_t) + ENTITY_ISLAND_PADDING;

	/* Create island for this container */
	mem_island_t island = Mem_CreateIsland(config->name ? config->name : "Entities", total_mem, config->tag, config->type);
	if (!island) return NULL;

	/* Allocate container structure from the island */
	e_container_struct_t *c = (e_container_struct_t *)Mem_IslandAlloc(island, sizeof(e_container_struct_t));
	if (!c) return NULL;

	memset(c, 0, sizeof(e_container_struct_t));
	c->island = island;
	c->capacity = config->max_entities;
	c->entity_size = MEM_ALIGN_32(config->entity_size);
	
	/* Segment the island memory */
	c->entity_data = (uint8_t *)Mem_IslandAlloc(island, data_size);
	c->handle_to_index = (uint32_t *)Mem_IslandAlloc(island, config->max_entities * sizeof(uint32_t));
	c->index_to_handle = (uint32_t *)Mem_IslandAlloc(island, config->max_entities * sizeof(uint32_t));
	c->free_handles = (uint32_t *)Mem_IslandAlloc(island, config->max_entities * sizeof(uint32_t));
	c->generations = (uint16_t *)Mem_IslandAlloc(island, config->max_entities * sizeof(uint16_t));

	/* Initialize Lookup Tables */
	for (uint32_t i = 0; i < c->capacity; i++) {
		c->free_handles[i] = (c->capacity - 1) - i; /* Fill free stack backwards */
		c->generations[i] = ENTITY_GEN_START;
		c->handle_to_index[i] = ENTITY_INVALID_INDEX;
	}
	c->free_stack_top = c->capacity;
	c->count = 0;

	RAMCAST_LOG("ramcast: Entity Container '%s' init. Capacity: %u, Mem: %s\n", 
				config->name, (unsigned int)c->capacity, mem_format_size(total_mem));

	return (e_container_t)c;
}

e_handle_t E_SpawnEntity(e_container_t container) {
	e_container_struct_t *c = (e_container_struct_t *)container;
	if (MEM_UNLIKELY(!c || c->count >= c->capacity || c->free_stack_top == 0)) return ENTITY_INVALID_HANDLE;

	/* 1. Get a handle slot */
	uint32_t h_idx = c->free_handles[--c->free_stack_top];
	uint16_t gen = c->generations[h_idx];
	
	/* 2. Setup mapping */
	uint32_t data_idx = c->count++;
	c->handle_to_index[h_idx] = data_idx;
	c->index_to_handle[data_idx] = h_idx;

	    /* 3. Zero out entity data using SQ for speed */
    uint8_t *entity_ptr = c->entity_data + (data_idx * c->entity_size);
    Mem_ZeroSQ(entity_ptr, c->entity_size);

#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
    /* Pre-allocate cache line for hot entity access */
    shz_dcache_alloc_line(entity_ptr);
#endif

	return MAKE_HANDLE(h_idx, gen);
}

void E_FreeEntity(e_container_t container, e_handle_t handle) {
	e_container_struct_t *c = (e_container_struct_t *)container;
	if (MEM_UNLIKELY(!c || handle == ENTITY_INVALID_HANDLE)) return;

	uint32_t h_idx = HANDLE_INDEX(handle);
	uint16_t gen = HANDLE_GEN(handle);

	/* Validate handle */
	if (MEM_UNLIKELY(h_idx >= c->capacity || c->generations[h_idx] != gen)) return;
	uint32_t data_idx_to_remove = c->handle_to_index[h_idx];
	if (data_idx_to_remove == ENTITY_INVALID_INDEX) return;

	/* --- SWAP AND POP (Magic for Performance) --- */
	uint32_t last_data_idx = --c->count;
	
	if (data_idx_to_remove != last_data_idx) {
		/* Move the last entity into the hole */
		uint8_t *dst = c->entity_data + (data_idx_to_remove * c->entity_size);
		uint8_t *src = c->entity_data + (last_data_idx * c->entity_size);
		
		/* Intelligent SQ Move: Fast burst */
		ram_pref(src);
		Mem_CopySQ(dst, src, c->entity_size);

		/* Update mapping for the moved entity */
		uint32_t moved_h_idx = c->index_to_handle[last_data_idx];
		c->handle_to_index[moved_h_idx] = data_idx_to_remove;
		c->index_to_handle[data_idx_to_remove] = moved_h_idx;
	}

	/* 4. Invalidate handle and return slot to free stack */
	c->handle_to_index[h_idx] = ENTITY_INVALID_INDEX;
	c->generations[h_idx]++;         /* Increment generation to invalidate stale handles */
	if (c->generations[h_idx] == 0) c->generations[h_idx] = ENTITY_GEN_START;
	
	c->free_handles[c->free_stack_top++] = h_idx;
}

void *E_HandleToPtr(e_container_t container, e_handle_t handle) {
	e_container_struct_t *c = (e_container_struct_t *)container;
	if (MEM_UNLIKELY(!c || handle == ENTITY_INVALID_HANDLE)) return NULL;

	uint32_t h_idx = HANDLE_INDEX(handle);
	uint16_t gen = HANDLE_GEN(handle);

	/* O(1) Validation & Resolution */
	if (MEM_LIKELY(h_idx < c->capacity && c->generations[h_idx] == gen)) {
		uint32_t data_idx = c->handle_to_index[h_idx];
		if (MEM_LIKELY(data_idx != ENTITY_INVALID_INDEX)) {
			return c->entity_data + (data_idx * c->entity_size);
		}
	}

	return NULL;
}

uint32_t E_GetCount(e_container_t container) {
	return container ? ((e_container_struct_t *)container)->count : 0;
}

void E_ForEach(e_container_t container, void (*callback)(void *entity)) {
	e_container_struct_t *c = (e_container_struct_t *)container;
	if (MEM_UNLIKELY(!c || !callback || c->count == 0)) return;

	uint8_t *ptr = c->entity_data;
	uint32_t count = c->count;
	size_t step = c->entity_size;

	for (uint32_t i = 0; i < count; i++) {
		/* Prefetch next entity (32-byte units) */
		if (i + 1 < count) {
			ram_pref(ptr + step);
		}
		
		callback(ptr);
		ptr += step;
	}
}

void *E_GetRawBuffer(e_container_t container) {
	return container ? ((e_container_struct_t *)container)->entity_data : NULL;
}
