# ramcast API Reference

**ramcast** is a high-performance memory allocator tailored for the Sega Dreamcast (SH-4). It provides Memory Islands, Tagged Allocations, and Store Queue optimizations.

---

## Core Memory Management

### `void Mem_Init(size_t initial_size)`
Initializes the memory system. Call **once** at startup.
- `initial_size`: Hint for memory scavenger. Pass `0` for auto-sizing.
- Claims available RAM between program end and stack.

### `void Mem_InitEx(void *start, size_t size)`
Initializes with a pre-allocated buffer.
- `start`: Pointer to memory pool (32-byte aligned).
- `size`: Pool size (min 64 KB).

### `void Mem_InitManagedHeap(size_t size)`
Initializes the managed heap (first-fit allocator) inside a "System" island.
- Must call `Mem_Init` first (or pass `0` to auto-init).
- `size`: Heap size. Defaults to 4 MB if 0.

### `void *Mem_Alloc(size_t size)`
malloc replacement. Returns 32-byte aligned memory.
- Tag: `RC_TAG_NONE`.
- Complexity: O(N) first-fit.

### `void *Mem_AllocTagged(size_t size, int tag)`
Allocates with a tag for bulk operations.
- Preferred tags: `RC_TAG_USER_BASE + X`.

### `void *Mem_Calloc(size_t n, size_t size)`
Allocate + zero-initialize.

### `void *Mem_Realloc(void *ptr, size_t size)`
Resize allocation. Copies old data. Returns NULL for island pointers.

### `void Mem_Free(void *ptr)`
Frees managed heap block. Validates magic + canary, coalesces neighbors.

### `char *Mem_StrDup(const char *str)`
### `char *Mem_StrDupTagged(const char *str, int tag)`
Duplicate string via ramcast allocator.

### `size_t Mem_BlockSize(void *ptr)`
Returns usable size of a managed heap block. Returns 0 for island pointers.

### `void Mem_FreeTag(int tag)`
Frees all blocks with a given tag (managed heap only).

### `void Mem_EraseTag(int tag)`
Hardware-accelerated wipe + free. Uses Store Queues to zero memory, then frees.
- Invalidates cache to prevent stale reads.
- Also wipes and resets islands with this tag.

### Helper Macros
- `RAMCAST_KB(x)`, `RAMCAST_MB(x)` — size literals.
- `RC_TAG_NONE`, `RC_TAG_SYSTEM`, `RC_TAG_ENTITIES` — built-in tags.
- `RC_TAG_USER_BASE` — start your custom tags here.

---

## Memory Islands

Isolated arenas for subsystems (Renderer, Audio, Level). O(1) bump allocation, no per-block metadata.

### `mem_island_t Mem_CreateIsland(const char *name, size_t size, int tag, ramcast_type_t type)`
Carves out RAM as an independent pool.
- `type`: `ISL_STATIC` or `ISL_TRANSIENT`.
- Returns: island handle.

### `void *Mem_IslandAlloc(mem_island_t island, size_t size)`
O(1) bump alloc from an island.
- No headers, no fragmentation.
- Individual blocks cannot be freed; reset the whole island.

### `void Mem_ClearIsland(mem_island_t island)`
Resets bump pointer to zero. Instant "free all". Does not wipe memory.

### `void Mem_EraseIsland(mem_island_t island)`
Store Queue wipe + reset. Zeros the entire island, then resets bump pointer.

### `void Mem_SetFallback(mem_island_t primary, mem_island_t fallback)`
Links a secondary island for overflow. If primary is full, fallback is tried.

### `void Mem_DestroyIsland(mem_island_t island)`
Releases island memory back to the pool.

---

## Optimized Memory Operations

### `void *Mem_Set(void *dest, int val, size_t size)`
memset wrapper. Uses platform-optimized path (SH4ZAM if available).

### `void *Mem_Set8(void *dest, uint8_t val, size_t count)`
### `void *Mem_Set16(void *dest, uint16_t val, size_t count)`
### `void *Mem_Set32(void *dest, uint32_t val, size_t count)`
Typed set operations. `Mem_Set16` and `Mem_Set32` use SQ acceleration on aligned buffers.

### `void *Mem_Copy(void *dest, const void *src, size_t size)`
memcpy wrapper.

### `void *Mem_Move(void *dest, const void *src, size_t size)`
memmove wrapper. Uses SH4ZAM or libfastmem when available.

### `void Mem_Zero(void *dest, size_t size)`
Inline: `Mem_Set(dest, 0, size)`.

### `void Mem_ZeroSQ(void *dest, size_t size)`
Store Queue zero. Requires 32-byte alignment, size multiple of 32.
On Linux: falls back to memset.

### `void Mem_CopySQ(void *dest, const void *src, size_t size)`
Store Queue copy. Same alignment requirements. On Linux: falls back to memcpy.

---

## Statistics

### `void Mem_Stats(void)`
Prints formatted report: total RAM, islands, managed heap usage.

### `void Mem_DumpMap(void)`
Platform-specific memory map dump (sbrk regions on DC, /proc/self/maps on Linux).

### `void Mem_DumpTag(int tag, size_t min_size)`
Dumps managed heap blocks matching a tag.

### `size_t Mem_GetTotalRAM(void)`
Returns total available RAM.

### `size_t Mem_GetTotalUsed(void)`
Returns total used memory across all islands.

### `size_t Mem_GetIslandUsed(int tag)`
### `size_t Mem_GetIslandCapacity(int tag)`
### `size_t Mem_GetIslandFree(int tag)`
Per-island query by tag.

### `size_t Mem_GetUsedByTag(int tag)`
Tagged usage across islands + managed heap.

### `const char *mem_format_size(size_t bytes)`
Human-readable size string (best-effist, 4-slot ring buffer).

---

## Guard / Canary

### `int Mem_CheckGuards(ramcast_island_t island)`
### `int Mem_CheckAllGuards(void)`
Verifies guard patterns on all blocks. Returns number of corrupted blocks.

### `void Mem_Check(const char *label)`
Full heap integrity check (magic, sentinel, canary, linkage). Aborts on corruption.

---

## Memory Management

### `void Mem_SetStackSafetyMargin(size_t size)`
Set stack margin before `Mem_Init`. Ignored if pool is already initialized.
