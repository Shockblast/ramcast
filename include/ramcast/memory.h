#ifndef RAMCAST_MEMORY_H
#define RAMCAST_MEMORY_H

#include <stddef.h>
#include <stdint.h>

void Mem_Init(size_t initial_size);
void Mem_InitEx(void *start, size_t size);
void Mem_InitManagedHeap(size_t size);

RAMCAST_ATTR_MALLOC void *Mem_Alloc(size_t size);
RAMCAST_ATTR_MALLOC void *Mem_AllocTagged(size_t size, int tag);
void Mem_Free(void *ptr);
RAMCAST_ATTR_MALLOC void *Mem_Calloc(size_t n, size_t size);
RAMCAST_ATTR_MALLOC void *Mem_Realloc(void *ptr, size_t size);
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
void Mem_CopyVRAM(void *dest, const void *src, size_t size);

void Mem_Upload8to16(
	void *vram_dest,
	const void *src_8bpp,
	int width,
	int height,
	int dest_stride,
	const uint16_t *lut_rgb565
);

const char *mem_format_size(size_t bytes);
size_t Mem_GetTotalRAM(void);

void Mem_Stats(void);
size_t Mem_GetTotalUsed(void);
size_t Mem_GetIslandUsed(int tag);
size_t Mem_GetIslandCapacity(int tag);
size_t Mem_GetIslandFree(int tag);
size_t Mem_GetUsedByTag(int tag);
void Mem_FreeTag(int tag);
void Mem_EraseTag(int tag);

ramcast_island_t Mem_CreateIsland(const char *name, size_t size, int tag, ramcast_type_t type);
void *Mem_IslandAlloc(ramcast_island_t island, size_t size);
void Mem_ClearIsland(ramcast_island_t island);
void Mem_EraseIsland(ramcast_island_t island);
void Mem_SetFallback(ramcast_island_t primary, ramcast_island_t fallback);
void Mem_DestroyIsland(ramcast_island_t island);

void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag);
int Mem_CheckGuards(ramcast_island_t island);
int Mem_CheckAllGuards(void);
int Mem_AnalyzeFragmentation(size_t *largest_free_block, size_t *total_free_bytes);

#endif /* RAMCAST_MEMORY_H */
