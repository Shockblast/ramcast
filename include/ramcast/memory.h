#ifndef RAMCAST_MEMORY_H
#define RAMCAST_MEMORY_H

#include <stddef.h>
#include "sh4.h"

/* Initialize the memory manager. Must be called at startup. */
void Mem_Init(size_t initial_size);

/* Initialize a managed heap island for general purpose allocations */
void Mem_InitManagedHeap(size_t size);

/* Generic Allocation (Tag 0) - Replaces malloc */
MEM_ATTR_MALLOC void *Mem_Alloc(size_t size);

/* Tagged Allocation - Replaces Z_TagMalloc */
MEM_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag);

/* Free Memory - Replaces free/Z_Free */
void Mem_Free(void *ptr);

/* Calloc - Replaces calloc */
MEM_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size);

/* Realloc - Replaces realloc */
MEM_ATTR_MALLOC void *Mem_Realloc(void *ptr, size_t size);

/* String Duplication - Replaces strdup */
MEM_ATTR_MALLOC char *Mem_StrDup(const char *str);

/* String Duplication with Tag */
MEM_ATTR_MALLOC char *Mem_StrDupTagged(const char *str, int tag);

/* Optimized Memory Operations */
void *Mem_Set(void *dest, int val, size_t count);
void *Mem_Set8(void *dest, uint8_t val, size_t count);
void *Mem_Set16(void *dest, uint16_t val, size_t count);
void *Mem_Set32(void *dest, uint32_t val, size_t count);
void *Mem_Copy(void *dest, const void *src, size_t count);
void *Mem_Move(void *dest, const void *src, size_t count);

/* Inline wrapper for zeroing memory */
static inline void Mem_Zero(void *dest, size_t size) {
	Mem_Set(dest, 0, size);
}

/**
 * Hardware-accelerated zeroing using SH-4 Store Queues.
 * Requirements: dest must be 32-byte aligned, size must be multiple of 32.
 * Bypasses cache for massive throughput.
 */
void Mem_ZeroSQ(void *dest, size_t size);

/**
 * Hardware-accelerated copy using SH-4 Store Queues.
 * Requirements: dest & src must be 32-byte aligned, size must be multiple of 32.
 * Ideal for "Swap and Pop" entity moves.
 */
void Mem_CopySQ(void *dest, const void *src, size_t size);

/**
 * Hardware-accelerated copy to VRAM (Area 4).
 * Saves and restores QACR registers to prevent conflicts.
 */
void Mem_CopyVRAM(void *dest, const void *src, size_t size);

/**
 * Specialized Hardware Upload: 8bpp -> RGB565 (VRAM).
 * Uses SQ for massive throughput and automatic register protection.
 * 
 * @param vram_dest  Destination in VRAM (32-byte aligned)
 * @param src_8bpp   Source 8-bit image
 * @param width      Width in pixels
 * @param height     Height in pixels
 * @param dest_stride Stride (width) of the destination texture in VRAM
 * @param lut_rgb565 Conversion LUT (256 uint16_t entries)
 */
void Mem_Upload8to16(
	void *vram_dest,
	const void *src_8bpp,
	int width,
	int height,
	int dest_stride,
	const uint16_t *lut_rgb565
);

/* Human-readable size formatting (e.g., "1.23 MB") */
const char *mem_format_size(size_t bytes);

/* Total Physical RAM Detected */
size_t Mem_GetTotalRAM(void);

/* Statistics */
void Mem_Stats(void);
size_t Mem_GetTotalUsed(void);
size_t Mem_GetIslandUsed(int tag);     /* Returns bytes used in island */
size_t Mem_GetIslandCapacity(int tag); /* Returns total bytes in island */
size_t Mem_GetIslandFree(int tag);     /* Returns remaining bytes in island */
size_t Mem_GetUsedByTag(int tag);
void Mem_FreeTag(int tag);
void Mem_EraseTag(int tag);       /* Wipes memory AND frees by tag */

/* ============================================= */
/* Island Management API                         */
/* ============================================= */

/**
 * Create a fixed-size memory island.
 * 
 * @param name  Human-readable name for debugging/stats
 * @param size  Total size of the island (budget)
 * @param tag   Tag associated with this island
 * @return      Handle to the new island, or NULL if allocation fails
 */
mem_island_t Mem_CreateIsland(const char *name, size_t size, int tag, mem_type_t type);

/**
 * Create a sequential memory island.
 * 
 * Automatically stacks the new island after the last one created.
 * Useful for one-way loading of level assets.
 * 
 * @param size  Total size of the island
 * @param tag   Tag associated with this island
 * @return      Handle to the new island, or NULL if no space remains
 */
mem_island_t Mem_CreateSequentialIsland(const char *name, size_t size, int tag, mem_type_t type);

/**
 * Allocate memory from a specific island.
 * 
 * Uses a lightning-fast O(1) bump allocator within the island.
 * 
 * @param island Handle to the source island
 * @param size   Number of bytes to allocate
 * @return       Pointer to allocated memory, or NULL if island is full
 */
void *Mem_IslandAlloc(mem_island_t island, size_t size);

/**
 * Reset an island to its initial empty state.
 * 
 * Extremely fast O(1) operation. Does not free memory to the system.
 * 
 * @param island Handle to the island to clear
 */
void Mem_ClearIsland(mem_island_t island);
void Mem_EraseIsland(mem_island_t island); /* Physically wipes with SQ */

/**
 * Link a fallback island to automatically handle overflows.
 * If 'primary' is full, Mem_IslandAlloc will attempt to allocate from 'fallback'.
 * 
 * @param primary   The main island logic relies on
 * @param fallback  The emergency spillover island (e.g. TEMP)
 */
void Mem_SetFallback(mem_island_t primary, mem_island_t fallback);

/**
 * Destroy an island and return its memory to the system.
 * 
 * @param island Handle to the island to destroy
 */
void Mem_DestroyIsland(mem_island_t island);

/* ============================================= */
/* Adaptive Allocation & Protection API           */
/* ============================================= */

/**
 * Adaptive allocation with fallback policy.
 * 
 * 1. Attempt primary island with 10% overflow safety.
 * 2. Attempt primary island with exact size.
 * 3. Attempt fallback island (emergency) with warning log.
 * 
 * @param size          Bytes to allocate
 * @param primary_tag   Tag of the preferred island
 * @param fallback_tag  Tag of the emergency island (e.g. TAG_TEMP)
 * @return              Pointer to allocation or NULL if both full
 */
void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag);

/**
 * Check if island guards are intact.
 * 
 * @param island  Handle to island
 * @return        1 if OK, 0 if corrupted
 */
int Mem_CheckGuards(mem_island_t island);

/**
 * Check all active islands for guard corruption.
 * 
 * @return  Number of corrupted islands found (0 for all OK)
 */
int Mem_CheckAllGuards(void);

/**
 * Analyze fragmentation in the managed heap.
 * 
 * Returns a score from 0 (Perfect) to 100 (Critical).
 * Populates debug info about largest free block if pointers are provided.
 */
int Mem_AnalyzeFragmentation(size_t *largest_free_block, size_t *total_free_bytes);

#endif /* RAMCAST_MEMORY_H */
