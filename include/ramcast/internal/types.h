#ifndef RAMCAST_INTERNAL_TYPES_H
#define RAMCAST_INTERNAL_TYPES_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "cache.h"
#include "buffer.h"

#define RAMCAST_KB(x) ((size_t)(x) * 1024)
#define RAMCAST_MB(x) ((size_t)(x) * 1024 * 1024)

#define RAMCAST_BLOCK_MAGIC    0x4D454D42
#define RAMCAST_BLOCK_SENTINEL 0xDEADBEEF
#define RAMCAST_ISLAND_MAGIC   0x49534C44

typedef enum {
	RAMCAST_STRATEGY_MANAGED = 0,
	RAMCAST_STRATEGY_LINEAR  = 1
} ramcast_strategy_t;

typedef enum {
	RAMCAST_ISL_STATIC = 0,
	RAMCAST_ISL_TRANSIENT = 1
} ramcast_type_t;

#define RAMCAST_TAG_NONE       0
#define RAMCAST_TAG_SYSTEM     1
#define RAMCAST_TAG_ENTITIES   2

#define RAMCAST_TAG_USER_BASE  1025

typedef struct ramcast_island_s *ramcast_island_t;

/* Backward-compatible aliases (public API) */
typedef ramcast_strategy_t mem_strategy_t;
typedef ramcast_type_t     mem_type_t;
typedef ramcast_island_t   mem_island_t;

#define RC_TAG_NONE          RAMCAST_TAG_NONE
#define RC_TAG_SYSTEM        RAMCAST_TAG_SYSTEM
#define RC_TAG_ENTITIES      RAMCAST_TAG_ENTITIES
#define RC_TAG_USER_BASE     RAMCAST_TAG_USER_BASE
#define MEM_STRATEGY_MANAGED RAMCAST_STRATEGY_MANAGED
#define MEM_STRATEGY_LINEAR  RAMCAST_STRATEGY_LINEAR
#define ISL_STATIC           RAMCAST_ISL_STATIC
#define ISL_TRANSIENT        RAMCAST_ISL_TRANSIENT

typedef struct ramcast_block_s {
	size_t size;
	int tag;
	int free; /* 0 = allocated, 1 = free, 2 = being wiped by Mem_EraseTag */
	uint32_t magic;
	uint32_t sentinel;
	struct ramcast_block_s *prev, *next;
	uint32_t padding[1];
} RAMCAST_ALIGNAS_SIZE(32) ramcast_block_t;

struct ramcast_island_s {
	char name[32];
	uint8_t *base;
	size_t size;
	size_t used;
	size_t high;   /* upper limit; high-end temporaries lower this */
	int tag;
	ramcast_strategy_t strategy;
	ramcast_type_t type;
	uint32_t magic;
	uint32_t epoch;
	int      buffer_mode;
	int      locked;
	ramcast_buffer_t buffer_head; /* STATIC buffers, creation order */
	ramcast_buffer_t buffer_tail; /* tail of the STATIC buffer list */
	struct ramcast_island_s *fallback;
	struct ramcast_island_s *next;
} RAMCAST_ALIGNAS_SIZE(32);

extern uint8_t *ramcast_pool;
extern size_t ramcast_pool_total;
extern uint8_t *ramcast_current_floor;
extern uint8_t *ramcast_internal_base;
extern size_t ramcast_internal_used;
extern size_t ramcast_internal_size; /* carved size (debug tracker sizing) */
extern struct ramcast_island_s *ramcast_island_head;
extern struct ramcast_island_s *ramcast_island_tail;
extern ramcast_block_t *ramcast_fast_head;
extern ramcast_block_t *ramcast_alloc_cursor; /* next-fit roving start (only under RAMCAST_NEXT_FIT; first-fit is the default) */
extern uint8_t *ramcast_managed_heap_end;
extern size_t ramcast_stack_margin;

/* Named regions: global linked list; tools can enumerate regions alongside
 * islands and buffers to build a memory hierarchy. */
#define RAMCAST_REGION_MAGIC   0x5245474E
struct ramcast_region_s;
struct ramcast_region_s {
	char name[32];
	uint8_t *base;
	size_t size;
	size_t used;
	int tag;
	struct ramcast_island_s *island;
	struct ramcast_region_s *next;
	uint32_t magic;
	struct ramcast_region_s *prev;
} RAMCAST_ALIGNAS_SIZE(32);
extern struct ramcast_region_s *ramcast_region_head;

void ramcast_region_init(void);

#define RAMCAST_PREFETCH_ISLAND(uni) ram_pref(uni)
#define RAMCAST_PREFETCH_ALLOC_TARGET(uni) \
	ram_pref((char *)(uni)->base + (uni)->used)

extern int ramcast_dbg_flags;
#define RAMCAST_DBG_CANARY  0x01
#define RAMCAST_DBG_FILL    0x02
#define RAMCAST_DBG_TRACK   0x04
#define RAMCAST_DBG_LOGGING 0x08

void Mem_Check(const char *label);
int  Mem_VerifyCanaries(const char *label);

const char *mem_format_size(size_t bytes);
float mem_percentage(size_t part, size_t total);
#define ramcast_format_size mem_format_size
#define ramcast_percentage mem_percentage

bool ramcast_free_locked(void *ptr, bool poison);
void *ramcast_managed_alloc(size_t size, int tag);
struct ramcast_island_s *ramcast_find_island_by_tag(int tag);
void *ramcast_internal_alloc(size_t size, size_t align);

#endif /* RAMCAST_INTERNAL_TYPES_H */
