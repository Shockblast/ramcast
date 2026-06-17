#ifndef RAMCAST_ENTITY_H
#define RAMCAST_ENTITY_H

#include <stdint.h>
#include <stddef.h>
#include "internal/types.h"

typedef uint32_t e_handle_t;

#define ENTITY_INVALID_HANDLE 0
#define ENTITY_INVALID_INDEX  0xFFFFFFFF
#define ENTITY_HANDLE_SHIFT   16
#define ENTITY_GEN_MASK       0xFFFF
#define ENTITY_GEN_START      1
#define ENTITY_ISLAND_PADDING 128
#define ENTITY_LOOKUP_TABLE_COUNT 3

typedef struct {
	const char *name;
	size_t entity_size;
	uint32_t max_entities;
	int tag;
	ramcast_type_t type;
} e_config_t;

typedef struct e_container_s *e_container_t;

e_container_t E_ContainerInit(const e_config_t *config);
e_handle_t E_SpawnEntity(e_container_t container);
void E_FreeEntity(e_container_t container, e_handle_t handle);
void *E_HandleToPtr(e_container_t container, e_handle_t handle);
void E_ForEach(e_container_t container, void (*callback)(void *entity));
uint32_t E_GetCount(e_container_t container);
void *E_GetRawBuffer(e_container_t container);

#endif /* RAMCAST_ENTITY_H */
