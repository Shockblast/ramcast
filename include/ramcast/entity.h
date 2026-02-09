#ifndef RAMCAST_ENTITY_H
#define RAMCAST_ENTITY_H

#include <stdint.h>
#include <stddef.h>
#include <ramcast/types.h>

/**
 * Entity Handle
 * 
 * A stable reference to an entity that remains valid even if the 
 * internal memory is moved or reordered (e.g., during Swap and Pop).
 * 
 * Layout: [31..16 Index] [15..0 Generation]
 */
typedef uint32_t e_handle_t;

#define ENTITY_INVALID_HANDLE 0
#define ENTITY_INVALID_INDEX  0xFFFFFFFF
#define ENTITY_HANDLE_SHIFT   16
#define ENTITY_GEN_MASK       0xFFFF
#define ENTITY_GEN_START      1
#define ENTITY_ISLAND_PADDING 128
#define ENTITY_LOOKUP_TABLE_COUNT 3  /* handle_to_index, index_to_handle, free_handles */

/**
 * Entity Container Configuration
 */
typedef struct {
	const char *name;      /* Name for the underlying island */
	size_t entity_size;    /* Size of a single entity struct */
	uint32_t max_entities; /* Capacity of the container */
	int tag;              /* Memory tag for the island */
	mem_type_t type;      /* Memory type (Static or Transient) */
} e_config_t;

/**
 * Entity Container (Opaque)
 */
typedef struct e_container_s *e_container_t;

/**
 * Initialize a new Entity Container.
 * 
 * Creates a dedicated island for entities and a lookup table for handles.
 */
e_container_t E_ContainerInit(const e_config_t *config);

/**
 * Spawn a new entity.
 * 
 * Returns a stable handle to the new entity.
 */
e_handle_t E_SpawnEntity(e_container_t container);

/**
 * Free an entity.
 * 
 * Uses "Swap and Pop" to keep the entity array dense (contiguous).
 */
void E_FreeEntity(e_container_t container, e_handle_t handle);

/**
 * Resolve a handle to a raw pointer.
 * 
 * Extremely fast lookup. Returns NULL if handle is invalid/stale.
 */
void *E_HandleToPtr(e_container_t container, e_handle_t handle);

/**
 * Iterate over all active entities.
 * 
 * Linear iteration over the contiguous dense array.
 */
void E_ForEach(e_container_t container, void (*callback)(void *entity));

/**
 * Get the current number of active entities.
 */
uint32_t E_GetCount(e_container_t container);

/**
 * Get the raw base pointer for bulk processing.
 * 
 * Use this for SH-4 optimized tight loops.
 */
void *E_GetRawBuffer(e_container_t container);

#endif /* RAMCAST_ENTITY_H */
