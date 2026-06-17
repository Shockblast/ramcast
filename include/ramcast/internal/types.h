#ifndef RAMCAST_TYPES_H
#define RAMCAST_TYPES_H

/* Size Utility Macros */
#define MEM_KB(x) ((size_t)(x) * 1024)
#define MEM_MB(x) ((size_t)(x) * 1024 * 1024)

/**
 * Memory Strategy
 * 
 * Defines how memory is allocated within an island.
 */
typedef enum {
	MEM_STRATEGY_MANAGED = 0, /* Best-fit heap (for frequent alloc/free) */
	MEM_STRATEGY_LINEAR  = 1  /* Linear stack (for persistent level data) */
} mem_strategy_t;

/**
 * Memory Island Type
 * 
 * Used for categorization in statistics.
 */
typedef enum {
	ISL_STATIC = 0,    /* Persistent, pre-allocated at startup */
	ISL_TRANSIENT = 1  /* Dynamic, usually cleared per-level */
} mem_type_t;

/**
 * Memory Tags
 * 
 * ramcast reserves tags 0-1024 for internal/system use.
 * User-defined tags should start from RC_TAG_USER_BASE.
 */
#define RC_TAG_NONE       0     /* General purpose, untracked */
#define RC_TAG_SYSTEM     1     /* Internal ramcast structures */
#define RC_TAG_ENTITIES   2     /* Entity Magic Container */

#define RC_TAG_USER_BASE  1025  /* First available tag for the user */

/**
 * Memory Island Handle
 * 
 * Opaque pointer to an island structure.
 */
typedef struct mem_island_s *mem_island_t;

#endif /* RAMCAST_TYPES_H */
