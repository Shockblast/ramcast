#ifndef RAMCAST_MEMORY_H
#define RAMCAST_MEMORY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
	void   *pool_addr;    /* NULL = auto-detect */
	size_t  pool_size;    /* 0 = auto-size (only when pool_addr is NULL) */
	size_t  heap_size;    /* managed heap size, 0 = default (4 MB) */
	size_t  stack_margin; /* 0 = default */
} MemConfig;

typedef struct {
	size_t total_ram;
	size_t total_used;
	size_t total_free;
	size_t total_islands;
	size_t managed_used;
	size_t managed_free;
	size_t total_reserved; /* pool carved into islands (floor offset) */
	int    fragmentation_score; /* 0 (none) .. 100 (worst) */
	size_t largest_free_block; /* largest free managed-heap block */
} MemStats;

void Mem_Init(const MemConfig *config);

RAMCAST_ATTR_MALLOC void *Mem_Alloc(size_t size);
RAMCAST_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag);
void Mem_Free(void *ptr);
RAMCAST_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size);
RAMCAST_ATTR_MALLOC void *Mem_CallocTagged(size_t n, size_t size, int tag);
void *Mem_Realloc(void *ptr, size_t size);
size_t Mem_BlockSize(void *ptr);
RAMCAST_ATTR_MALLOC char *Mem_StrDup(const char *str);
RAMCAST_ATTR_MALLOC char *Mem_StrDupTagged(const char *str, int tag);

void *Mem_Set(void *dest, int val, size_t count);
void *Mem_Set8(void *dest, uint8_t val, size_t count);
void *Mem_Set16(void *dest, uint16_t val, size_t count);
void *Mem_Set32(void *dest, uint32_t val, size_t count);
void *Mem_Copy(void *dest, const void *src, size_t count);
void *Mem_Move(void *dest, const void *src, size_t count);

static inline void Mem_Zero(void *dest, size_t size) {
	Mem_Set(dest, 0, size);
}

void Mem_ZeroSQ(void *dest, size_t size);
void Mem_CopySQ(void *dest, const void *src, size_t size);

const char *mem_format_size(size_t bytes);
size_t Mem_GetTotalRAM(void);

void Mem_Stats(FILE *out, int level);
void Mem_GetStats(MemStats *stats);
void Mem_GetTagStats(MemStats *stats, int tag);
void Mem_DumpMap(void);
void Mem_DumpTag(int tag, size_t min_size);
void Mem_FreeTag(int tag);
void Mem_EraseTag(int tag);

/* Ownership queries (snapshot, no lock). For malloc/free wrappers. */
int Mem_Owns(const void *ptr);
int Mem_IsManaged(const void *ptr);
int Mem_IsIslandPtr(const void *ptr);
int Mem_IsReady(void);

ramcast_island_t Mem_CreateIsland(const char *name, size_t size, int tag, ramcast_type_t type);
void *Mem_IslandAlloc(ramcast_island_t island, size_t size);
void Mem_ClearIsland(ramcast_island_t island);
void Mem_EraseIsland(ramcast_island_t island);
size_t Mem_IslandMark(ramcast_island_t island);
int Mem_IslandRelease(ramcast_island_t island, size_t mark);
/* High-end temporary allocations inside a sequential island. They lower
 * `high` (never `used`), do not touch named buffers/epoch, and are
 * released by restoring the mark returned by Mem_IslandHighMark. */
size_t Mem_IslandHighMark(ramcast_island_t island);
void *Mem_IslandAllocHigh(ramcast_island_t island, size_t size);
int Mem_IslandHighRelease(ramcast_island_t island, size_t mark);
void Mem_SetFallback(ramcast_island_t primary, ramcast_island_t fallback);
void Mem_DestroyIsland(ramcast_island_t island);
/* Finds an island by name (e.g. "System" for the managed heap, to anchor
 * named regions over zone allocations). Returns NULL if not found. */
ramcast_island_t Mem_FindIsland(const char *name);

void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag);
int Mem_CheckGuards(ramcast_island_t island);
int Mem_CheckAllGuards(void);

/* === Island Lock Control === */
/* Freezes an island: blocks allocation, high-end temps, release, clear,
 * erase, destroy, fallback changes and STATIC buffer Create/Destroy/Resize.
 * Queries, existing buffers, DYNAMIC buffers and region metadata still work. */
void Mem_IslandLock(ramcast_island_t island);
void Mem_IslandUnlock(ramcast_island_t island);

/* === Buffer API === */

RAMCAST_ATTR_MALLOC ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island,
	const char *name, size_t size, int tag);
RAMCAST_ATTR_MALLOC ramcast_buffer_t Mem_BufferCreateDynamic(const char *name,
	size_t initial_size, size_t max_size, int tag);

void          *Mem_BufferData(ramcast_buffer_t buf);
const char    *Mem_BufferName(ramcast_buffer_t buf);
size_t         Mem_BufferSize(ramcast_buffer_t buf);
size_t         Mem_BufferCapacity(ramcast_buffer_t buf);
int            Mem_BufferTag(ramcast_buffer_t buf);
ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf);
ramcast_island_t   Mem_BufferIsland(ramcast_buffer_t buf);

int  Mem_BufferResize(ramcast_buffer_t buf, size_t new_size);
void Mem_BufferLoad(ramcast_buffer_t buf, const void *data, size_t size);
void Mem_BufferZero(ramcast_buffer_t buf);
void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val);
void Mem_BufferDestroy(ramcast_buffer_t buf);

ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name);
ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island);
ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf);
int Mem_BufferCount(ramcast_island_t island);
void Mem_DumpBuffers(ramcast_island_t island);
void Mem_DumpAllBuffers(void);

/* ------------------------------------------------------------------ */
/* Named regions (optional).                                           */
/* Hierarchical memory breakdown by range containment, without changing */
/* the rest of the API. Zero cost when unused: nothing is allocated     */
/* unless the application creates a region.                             */
/* ------------------------------------------------------------------ */
typedef struct ramcast_region_s ramcast_region_s;
typedef ramcast_region_s *ramcast_region_t;

/* Creates a named region inside `island`. The range [base, base+size)
 * should lie within the island; containment is not validated at runtime
 * (this is reporting metadata). Returns NULL on invalid arguments. */
ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name,
                                  void *base, size_t size, int tag);
void Mem_RegionDestroy(ramcast_region_t region);
void Mem_RegionClear(ramcast_island_t island);
/* Reports that `bytes` starting at `ptr` are in use. Returns the region
 * containing `ptr`, or NULL if none matches. */
ramcast_region_t Mem_RegionCommit(void *ptr, size_t bytes);
void Mem_RegionReset(ramcast_region_t region);   /* used = 0 (without destroying) */
size_t Mem_RegionUsed(ramcast_region_t region);
size_t Mem_RegionSize(ramcast_region_t region);
const char *Mem_RegionName(ramcast_region_t region);
ramcast_region_t Mem_RegionFirst(ramcast_island_t island);
ramcast_region_t Mem_RegionNext(ramcast_region_t region);

#endif /* RAMCAST_MEMORY_H */
