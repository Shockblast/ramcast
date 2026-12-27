# ramcast API Reference

**ramcast** is a high-performance memory allocator tailored for the Sega Dreamcast (SH-4). It provides Memory Islands, Tagged Allocations, and Store Queue optimizations.

---

## Core Memory Management

### `void Mem_Init(const MemConfig *config)`
Initializes the memory system. Call **once** at startup.
```c
typedef struct {
    void   *pool_addr;    // NULL = auto-detect
    size_t  pool_size;    // 0 = auto-size
    size_t  heap_size;    // managed heap size, 0 = default (4 MB)
    size_t  stack_margin; // 0 = default (32 KB PC, 1 MB DC)
} MemConfig;

// Simple init with managed heap:
Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });
```

Threading: on Linux the allocator is mutex-protected (recursive
mutex). On Dreamcast the lock disables interrupts, so allocations
from interrupt handlers are not a supported pattern; do not call
`Mem_*` from ISRs. Call `Mem_Init` once from the main thread at
startup — the auto-init in `Mem_Alloc`/`Mem_CreateIsland` is a
fallback, not a synchronization mechanism.

### `void *Mem_Alloc(size_t size)`
malloc replacement. Returns 32-byte aligned memory.
- Tag: `RC_TAG_NONE`.
- Complexity: O(N) first-fit by default; `RAMCAST_NEXT_FIT` enables the hybrid roving-cursor search.

### `void *Mem_AllocTagged(size_t size, int tag)`
Allocates with a tag for bulk operations.
- Preferred tags: `RC_TAG_USER_BASE + X`.
- Routing: if an island exists with this tag, the allocation comes
  from that island first (O(1) bump; NOT individually freeable or
  reallocable, and `Mem_BlockSize` returns 0). If the island is full
  it silently falls back to the managed heap, so pointers with the
  same tag may come from either place. Use a tag with no island (or
  `Mem_Alloc`) when you need guaranteed managed-heap semantics.

### `void *Mem_Calloc(size_t n, size_t size)`
Allocate + zero-initialize (overflow-checked, returns NULL on overflow).

### `void *Mem_CallocTagged(size_t n, size_t size, int tag)`
Tagged allocate + zero-initialize (overflow-checked).

### `void *Mem_Realloc(void *ptr, size_t size)`
Resize a managed allocation. Grows in place into an adjacent free block when
possible and splits a large tail on shrink; otherwise copies old data to a new
managed block. Returns NULL for island pointers (old pointer preserved).

### `void Mem_Free(void *ptr)`
Frees managed heap block. Validates magic + canary, coalesces neighbors.

### `char *Mem_StrDup(const char *str)`
### `char *Mem_StrDupTagged(const char *str, int tag)`
Duplicate string via ramcast allocator.

### `size_t Mem_BlockSize(void *ptr)`
Returns usable size of a managed heap block. Returns 0 for island pointers.

### `void Mem_FreeTag(int tag)`
Frees all managed-heap blocks with a given tag AND clears every island
with that tag (bump memory reclaimed instantly; buffers in those
islands are invalidated via epoch — do not touch their handles after).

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
- Respects lower/upper bounds (`used <= high <= size`): fails (or tries
  the fallback island) if the gap left by high-end temporaries is insufficient.

### `size_t Mem_IslandMark(ramcast_island_t island)`
Returns the current low bump offset (`used`), for use with
`Mem_IslandRelease`. Returns 0 for an invalid island.

### `int Mem_IslandRelease(ramcast_island_t island, size_t mark)`
Rewinds the low bump pointer to `mark`. `mark` must be 32-byte aligned,
`<= island->high` (never overlaps active high-end temporaries) and
`>= 0`; growing past `used` is allowed up to `high` but exposes
uninitialized memory (caller owns zeroing). Returns 0 on success, -1 on
invalid arguments. Invalidates STATIC buffer handles via the epoch.
Does not release high-end temporaries (use `Mem_IslandHighRelease`).

### High-End Temporaries
An island also supports temporary allocations from its top downward,
without touching `used`, the epoch or the named-buffer list. This lets
low long-lived data and transient workspace share one island:

```c
size_t mark = Mem_IslandHighMark(island);
void *tmp = Mem_IslandAllocHigh(island, 64 * 1024);
/* ... use tmp ... */
Mem_IslandHighRelease(island, mark); /* restores upper range */
```

#### `size_t Mem_IslandHighMark(ramcast_island_t island)`
Returns the current upper boundary (`high`; starts at `island->size` and
decreases as high-end temporaries are allocated). Returns 0 for an
invalid island.

#### `void *Mem_IslandAllocHigh(ramcast_island_t island, size_t size)`
Allocates 32-byte aligned `size` bytes from the top downward by lowering
`high`. Returns NULL if invalid, `size` overflows, or the gap between
`used` and `high` is insufficient. Does not touch `used`, `epoch` or
STATIC buffers.

#### `int Mem_IslandHighRelease(ramcast_island_t island, size_t mark)`
Restores `high` to a `mark` obtained from `Mem_IslandHighMark` (LIFO /
nested marks). Requires `mark` to be 32-byte aligned, `<= island->size`,
`>= island->used`, and `>= island->high` (mark must not shrink capacity
below the current boundary). Returns 0 on success, -1 on failure.
Does not touch `used`, `epoch`, buffers or regions. When the debug
companion fill flag is active, the released range is filled.

`Mem_ClearIsland` / `Mem_EraseIsland` reset both `used` and `high`
(`high = size`). Statistics (`Mem_GetStats`, `Mem_GetTagStats`,
`Mem_Stats`) count high-end temporaries as used (`used + (size - high)`).

### `void Mem_ClearIsland(mem_island_t island)`
Resets bump pointer to zero. Instant "free all". Does not wipe memory.

### `void Mem_EraseIsland(mem_island_t island)`
Store Queue wipe + reset. Zeros the entire island, then resets bump pointer.

### `void Mem_SetFallback(mem_island_t primary, mem_island_t fallback)`
Links a secondary island for overflow. If primary is full, fallback is tried.

### `void Mem_DestroyIsland(mem_island_t island)`
Unlinks the island from the pool chain, clears its named regions and any
fallback links pointing to it, and invalidates its buffers. Sequential
pool space is reclaimed only when this island is the most recently carved
one (the bump floor can only rewind); otherwise the carved bytes remain
reserved for the allocator's lifetime.

### `mem_island_t Mem_FindIsland(const char *name)`
Finds an island by name (e.g. `"System"` for the managed heap, to anchor
named regions over zone allocations). Returns NULL if not found.

### `void Mem_IslandLock(ramcast_island_t island)`
Lock island: prevents `Mem_BufferCreate` and `Mem_BufferDestroy` on this island.
Existing buffers remain readable/writable.

### `void Mem_IslandUnlock(ramcast_island_t island)`
Unlock island: re-enables Create/Destroy.

---

## Named Buffers (Buffer API)

Buffers provide named, taggable regions within islands (STATIC) or managed heap (DYNAMIC).

### STATIC Buffers (Island-backed)

#### `ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island, const char *name, size_t size, int tag)`
Creates a fixed-size buffer inside an island. Returns NULL if no space.
- Activates `buffer_mode` on the island on first creation.
- Data pointer is always 32-byte aligned.
- Pop-last: destroying the last buffer reclaims its space.

### DYNAMIC Buffers (Managed-heap-backed)

#### `ramcast_buffer_t Mem_BufferCreateDynamic(const char *name, size_t initial_size, size_t max_size, int tag)`
Creates a resizable buffer backed by the managed heap (tag never routes its
data to an island).
- Header lives in Internal Island.
- `max_size`: hard limit for growth. 0 = unlimited.

### Accessors

#### `void *Mem_BufferData(ramcast_buffer_t buf)`
#### `const char *Mem_BufferName(ramcast_buffer_t buf)`
#### `size_t Mem_BufferSize(ramcast_buffer_t buf)`
#### `size_t Mem_BufferCapacity(ramcast_buffer_t buf)`
Usable capacity of the buffer. For STATIC buffers this excludes the debug
canary tail reserved outside the user payload.

#### `int Mem_BufferTag(ramcast_buffer_t buf)`
#### `ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf)`
#### `ramcast_island_t Mem_BufferIsland(ramcast_buffer_t buf)`
Returns the owning island (NULL for DYNAMIC).

### Operations

#### `void Mem_BufferLoad(ramcast_buffer_t buf, const void *data, size_t size)`
Copies data into the buffer. Clamps to buffer size.

#### `void Mem_BufferZero(ramcast_buffer_t buf)`
Zeros the entire buffer.

#### `void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val)`
Fills the buffer with a byte pattern.

#### `int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size)`
Resizes buffer. DYNAMIC: always works (up to max_size). STATIC: only if buffer is the last one in the island. Returns 0 on success, -1 on failure.

#### `void Mem_BufferDestroy(ramcast_buffer_t buf)`
Destroys buffer. STATIC: marks invalid; if it's the last buffer, bumps pointer back. DYNAMIC: frees managed heap memory (always managed, even if the tag names an island) and recycles its header, so create/destroy cycles do not exhaust the Internal Island.

Buffer contract notes:

- After `Mem_ClearIsland`/`Mem_EraseIsland`/`Mem_IslandRelease`, STATIC
  handles are invalid: every accessor returns NULL/0 and operations
  no-op (epoch check). Handles are raw pointers into bump memory, so
  once a slot is reused a stale handle is indistinguishable from the
  new buffer — never touch a handle after clearing its island.
- Plain `Mem_IslandAlloc` and buffers may be mixed in the same island;
  buffer enumeration follows the island's buffer list.
- `Mem_IslandAllocHigh` / `Mem_IslandHighRelease` do not bump the epoch:
  STATIC buffers below `high` stay valid while high-end temporaries are
  allocated and released. Buffer creation/resize respects `high`.
- `Mem_IslandLock` blocks Create, Destroy **and Resize** (STATIC).

### Navigation

#### `ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island)`
#### `ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf)`
#### `ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name)`
#### `int Mem_BufferCount(ramcast_island_t island)`

### Dump

#### `void Mem_DumpBuffers(ramcast_island_t island)`
Prints all buffers in a specific island (uses `RAMCAST_LOG`).

#### `void Mem_DumpAllBuffers(void)`
Prints all buffers across all islands plus DYNAMIC buffers.

---

## Named Regions (Region API)

Optional hierarchical breakdown of an island into named sub-ranges (e.g.
inside a buffer: "leafs", "faces", "lightmap"). Memory is only tracked
when the application registers regions; the rest is reported as an
unnamed remainder of the parent in the resulting hierarchy.

#### `ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name, void *base, size_t size, int tag)`
Creates a named region at `[base, base+size)` inside `island`. Containment
is not validated at runtime (this is reporting metadata). Returns NULL on
invalid arguments.

#### `void Mem_RegionDestroy(ramcast_region_t region)`
Removes the region from the registry.

#### `void Mem_RegionClear(ramcast_island_t island)`
Removes all regions belonging to an island.

#### `ramcast_region_t Mem_RegionCommit(void *ptr, size_t bytes)`
Reports that `bytes` starting at `ptr` are in use (raises `used` if this
extends the high-water mark). Returns the region containing `ptr`, or NULL.

#### `void Mem_RegionReset(ramcast_region_t region)`
Sets `used` to 0 without destroying the region.

#### `size_t Mem_RegionUsed(ramcast_region_t region)`
Bytes marked as used in the region.

#### `size_t Mem_RegionSize(ramcast_region_t region)`
Size of the region's range.

#### `const char *Mem_RegionName(ramcast_region_t region)`

#### `ramcast_region_t Mem_RegionFirst(ramcast_island_t island)`
#### `ramcast_region_t Mem_RegionNext(ramcast_region_t region)`
First/Next enumeration.

Backward-compatible aliases: `mem_region_t`, `Mem_RegionCreateTagged`.

---

## Linker --wrap Interceptors (optional, `libramcast_wrap_*`)

Routes third-party `malloc/free/calloc/realloc/memalign` through ramcast.
Link the wrap lib plus linker flags (the base lib never defines `__wrap_*`
so Valgrind/ASAN builds stay clean by not linking it):

```makefile
LDFLAGS += -lramcast_wrap_pc -lramcast_pc -Wl,--wrap=malloc \
           -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc \
           -Wl,--wrap=memalign
```

Do NOT add `--wrap=posix_memalign` (the Linux backend reserves its pool
with it). `strdup/strndup` need no wrapper; they call `malloc` internally.

### `void Mem_WrapSetTag(int tag)` / `int Mem_WrapGetTag(void)`
Tag for wrapped allocations. Prefer a managed-only tag: island (bump)
pointers are no-ops in `__wrap_free` and `__wrap_realloc` returns NULL for
them (old pointer preserved), mirroring `Mem_Realloc`.

### `void Mem_WrapSetFallback(Mem_WrapFallbackFn fn, void *ctx)` / `void Mem_WrapClearFallback(void)`
Embedder hook consulted BEFORE ramcast; return NULL to decline. The `zero`
flag is 1 on the calloc path (the returned block must already be zeroed).

```c
typedef void *(*Mem_WrapFallbackFn)(size_t size, size_t align, int zero, void *ctx);
```

---

## Optimized Memory Operations

### `void *Mem_Set(void *dest, int val, size_t size)`
memset wrapper. Uses platform-optimized path (SH4ZAM if available).

### `void *Mem_Set8(void *dest, uint8_t val, size_t count)`
### `void *Mem_Set16(void *dest, uint16_t val, size_t count)`
### `void *Mem_Set32(void *dest, uint32_t val, size_t count)`
Typed set operations, returning the original `dest` pointer (memset-style).
`Mem_Set16` and `Mem_Set32` use SQ acceleration on aligned buffers.

### `void *Mem_Copy(void *dest, const void *src, size_t size)`
memcpy wrapper.

### `void *Mem_Move(void *dest, const void *src, size_t size)`
memmove wrapper. Uses SH4ZAM or libfastmem when available.

### `void Mem_Zero(void *dest, size_t size)`
Inline: `Mem_Set(dest, 0, size)`.

### `void Mem_ZeroSQ(void *dest, size_t size)`
Store Queue zero. Unaligned heads/tails are handled with scalar writes; the
32B-multiple body invalidates its cached lines and uses KOS SQ bursts
(`sq_clr`) on Dreamcast, then drains with `sq_wait()`. On Linux: falls back
to memset (so PC runs do not validate the SQ path).

### `void Mem_CopySQ(void *dest, const void *src, size_t size)`
Aligned copy: requires 32B-aligned `dest`, 8B-aligned `src` and a 32B-multiple
size, otherwise falls back to `Mem_Copy`. On Dreamcast with SH4ZAM, cacheable
system RAM uses the cached `shz_memcpy32` path (faster than SQ for cached
RAM); uncached/VRAM/TA destinations use the Store Queues (`shz_sq_memcpy32`
under KOS `sq_lock`, or KOS `sq_cpy` without SH4ZAM). On Linux: memcpy.

---

## Statistics

### `void Mem_Stats(FILE *out, int level)`
Prints formatted report: total RAM, islands, managed heap usage, fragmentation.

Fields: `total_used` is payload in use (island `used` plus high-end
temporary space `size - high` plus allocated managed blocks); `total_reserved` is pool carved into islands
(headers, guards and unused island space included); `total_free` is
pool still available to carve new islands. Reserved-but-unused island
space is neither, so `total_used + total_free != total_ram`.
`largest_free_block` is the largest single free managed-heap block
(compare against `managed_free` to judge external fragmentation
alongside `fragmentation_score`).

### `void Mem_GetStats(MemStats *stats)`
### `void Mem_GetTagStats(MemStats *stats, int tag)`
Fills a `MemStats` struct with current memory counters.

### `void Mem_DumpMap(void)`
Platform-specific memory map dump (color-coded map on DC, stub on Linux).

### `void Mem_DumpTag(int tag, size_t min_size)`
Dumps managed heap blocks matching a tag (first 8 bytes each).

### `size_t Mem_GetTotalRAM(void)`
Returns total available RAM.

---

## Guard / Canary

### `int Mem_CheckGuards(ramcast_island_t island)`
### `int Mem_CheckAllGuards(void)`
Verifies guard patterns on all blocks. Returns number of corrupted blocks.

### `void Mem_Check(const char *label)`
Full heap integrity check (magic, sentinel, canary, linkage). Aborts on corruption.

### `int Mem_VerifyCanaries(const char *label)`
Scans all managed blocks for dead canaries. Returns count of corrupted blocks.

---

## Debug Companion (`libramcast_debug`)

Activated at link time: `-Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc`.
The internal hooks are weak no-ops in the base library. The public debug API requires linking `libramcast_debug`; `Mem_DebugSnapshot` is the only public debug function that also has a weak no-op stub in the base library.

### Log Levels
```c
#define RC_DBG_NONE  0
#define RC_DBG_ERROR 1
#define RC_DBG_WARN  2
#define RC_DBG_INFO  3
#define RC_DBG_TRACE 4
```

### `void Mem_SetDebugLevel(int level)`
Set runtime log level. Messages above this level are suppressed.

### `void Mem_SetDebugOutput(uint32_t flags)`
Control output destination:
```c
#define RC_DBG_OUT_SERIAL  0x01  // stdout / dbgio_printf
#define RC_DBG_OUT_FILE    0x02  // file on VMU/SD (DC) or /tmp (PC)
#define RC_DBG_OUT_BOTH    0x03  // serial + file
```

### `void Mem_SetDebugFile(const char *path)`
Set log file path (only used when `RC_DBG_OUT_FILE` is set).

### `void Mem_SetDebugCallback(void (*fn)(int level, const char *msg))`
Install a custom log handler. Called for every log message.

### `void Mem_DebugCheck(void)`
Full heap integrity scan with logging. Calls `Mem_Check` internally.

### `void Mem_DebugLeakReport(void)`
Lists all unfreed allocations with tag, size and the source location recorded by the debug hook (currently the internal allocation call site). Uses an internal hash table sized to fit the Internal Island (8192 slots with `RAMCAST_INTERNAL_KB=512`, fewer with a warning otherwise; if it does not fit at all the report says tracking is DISABLED rather than "no leaks").

### `void Mem_DebugCanaryReport(void)`
Scans all managed blocks for dead canaries and reports them.

### `void Mem_DebugCrashDump(void)`
Prints complete snapshot: pool info, all islands, managed heap summary, block counts, fragmentation. Useful for post-mortem analysis.

### `void Mem_DebugSnapshot(const char *path)`
Writes a binary snapshot of ramcast metadata (pool layout, internal
island, islands, buffers, managed-heap bounds) for offline inspection.
It does not contain heap/island memory contents.
- File format: `"RCMP"` magic header + section-based (pool, internal island, islands, buffers, managed heap).
- Uses stdio file I/O (available in PC and Dreamcast debug builds).
- Weak stub in base library (no-op without debug companion).

### Debug Features Table

| Feature | Flag (in `ramcast_dbg_flags`) | Description |
|---------|------|-------------|
| Canary | `RAMCAST_DBG_CANARY` | Writes `0xDEADCAFE` at end of each allocation, verified on free |
| Fill | `RAMCAST_DBG_FILL` | `0xCD` on allocation, `0xFA` on free — detects UAF and uninit reads |
| Track | `RAMCAST_DBG_TRACK` | Records every alloc/free for leak detection |
| Logging | `RAMCAST_DBG_LOGGING` | Level-filtered logging with file:line info |

All features are enabled by default when the debug library is linked. Fine-tune at runtime:
```c
Mem_SetDebugLevel(RC_DBG_TRACE);
Mem_SetDebugOutput(RC_DBG_OUT_SERIAL);
```

---

## Memory Management

### `void Mem_SetStackSafetyMargin(size_t size)`
Set stack margin before `Mem_Init`. Ignored if pool is already initialized.
