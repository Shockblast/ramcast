# ramcast API Reference

**ramcast** is a memory manager for the Sega Dreamcast (SH-4) and Linux.
It provides a tagged managed heap, memory islands, named buffers/regions,
Store Queue helpers and an optional debug companion.

Public headers:

```c
#include <ramcast/ramcast.h>   /* main API + debug API */
#include <ramcast/wrap.h>      /* optional --wrap interceptors */
```

Quick type/tag reference:

- `ramcast_island_t`, `ramcast_buffer_t`, `ramcast_region_t` (opaque handles)
- `ramcast_type_t`: `RAMCAST_ISL_STATIC` (ordinary pool) or `RAMCAST_ISL_TRANSIENT`
- `ramcast_buf_type_t`: `RAMCAST_BUF_STATIC` (island-backed) or `RAMCAST_BUF_DYNAMIC` (heap-backed)
- Tags: `RC_TAG_NONE` (0), `RC_TAG_SYSTEM` (1), `RC_TAG_ENTITIES` (2),
  `RC_TAG_USER_BASE` (1025) for application tags
- Size helpers: `RAMCAST_KB(x)`, `RAMCAST_MB(x)`

## Core Memory Management

### `MemConfig` and `void Mem_Init(const MemConfig *config)`

Initializes the memory system. Call once at startup; subsequent calls are
ignored (`Mem_Init` does nothing once a pool exists). `config == NULL` uses
all defaults.

```c
typedef struct {
    void   *pool_addr;    /* NULL = reserve a pool automatically */
    size_t  pool_size;    /* requested/ceiling pool size; 0 = auto */
    size_t  heap_size;    /* managed heap ("System" island) size; 0 = 4 MB */
    size_t  stack_margin; /* 0 = default (32 KB PC, 1 MB DC) */
} MemConfig;
```

- **Reservation:** with `pool_addr == NULL`, the platform reserves memory
  (`sbrk` up to the stack margin on Dreamcast; `posix_memalign` on Linux,
  where `pool_size == 0` means 32 MB). On Dreamcast a non-zero `pool_size`
  is a ceiling: it reserves `min(available, pool_size)`. An explicit
  `pool_addr` pool is aligned up to 32 bytes and needs at least 64 KB.
- **Internal Island:** an internal island (size `RAMCAST_INTERNAL_KB`,
  default 8 KB, capped to half the pool) is carved from the top of the
  pool. It holds DYNAMIC buffer headers and region nodes; the debug
  companion also allocates its leak tracker there. It is excluded from
  `ramcast_pool_total` and `MemStats.total_ram`.
- **Heap:** a `"System"` island with `RC_TAG_NONE` becomes the managed heap.
- **Threading:** on Linux the allocator uses a recursive mutex
  (`platform_mutex_init()`). On Dreamcast the lock disables interrupts; do
  not call `Mem_*` from interrupt handlers/ISRs. Auto-init in allocation
  entry points is a fallback, not a synchronization mechanism — initialize
  once from the main thread.

### `void Mem_SetStackSafetyMargin(size_t size)`

Sets the margin left between the pool and the stack before auto-reserving
memory. Default is 32 KB on Linux and 1 MB on Dreamcast. Must be called
before `Mem_Init`; ignored (with a warning if logging is enabled) after the
pool exists. A non-zero `MemConfig.stack_margin` takes precedence.

### `void *Mem_Alloc(size_t size)` / `void *Mem_AllocTagged(size_t size, int tag)`

Managed-heap allocation; amounts are rounded up to 32-byte alignment and
returned pointers are 32-byte aligned. Requests smaller than 32 bytes get a
minimum 32-byte block. Allocation auto-initializes the pool if needed.

- `Mem_Alloc` uses `RC_TAG_NONE`.
- `Mem_AllocTagged`: if an island with the same tag exists, the allocation
  is served from that island first (O(1) bump; not individually freeable or
  reallocable, `Mem_BlockSize()` returns 0, and `Mem_Free()` is a no-op).
  If the island and its fallback chain are full, allocation falls back to
  the managed heap with the same tag. Use a tag with no island (or
  `Mem_Alloc`) when managed-heap semantics are required.
- Search strategy: first-fit from the head is the default. Building with
  `-DRAMCAST_NEXT_FIT` enables a hybrid roving-cursor search (large
  requests > 16 KB use best-fit; small requests use a bounded next-fit
  window).
- Returns NULL on out-of-memory or size overflow.

### `void *Mem_AllocAdaptive(size_t size, int primary_tag, int fallback_tag)`

Island-only allocation: tries the island owning `primary_tag`, then the
island owning `fallback_tag`, and logs a warning when the fallback is used.
Returns NULL if neither island exists or both are full; it does **not**
fall back to the managed heap (unlike `Mem_AllocTagged`).

### `void *Mem_Calloc(size_t n, size_t size)` / `void *Mem_CallocTagged(size_t n, size_t size, int tag)`

Overflow-checked zero-initialized allocation (`n * size`); returns NULL on
overflow or OOM. Equivalent to allocate + zero.

### `void *Mem_Realloc(void *ptr, size_t size)`

Resizes a managed-heap block.
- `ptr == NULL` → `Mem_Alloc(size)`; `size == 0` → `Mem_Free(ptr)` and NULL.
- Foreign or island pointers return NULL and leave the pointer untouched.
- Shrinking keeps the block and splits off a tail when it is large enough.
- Growing uses the next block in place when it is free; otherwise copies
  the old usable bytes into a new managed block and zeroes the new tail.
- Returns NULL on failure (or invalid/freed pointer); the old allocation
  remains valid on copy failure.

### `void Mem_Free(void *ptr)`

Frees a managed-heap block (validates magic/canary when the debug companion
is active and coalesces adjacent free blocks). NULL, island pointers and
foreign pointers are ignored.

### `char *Mem_StrDup(const char *str)` / `char *Mem_StrDupTagged(const char *str, int tag)`

Duplicates a NUL-terminated string through the allocator. Returns NULL for
a NULL input or OOM.

### `size_t Mem_BlockSize(void *ptr)`

Returns the usable size of a managed-heap block (excluding any debug canary
tail). Returns 0 for island/foreign/freed pointers.

### `void Mem_FreeTag(int tag)` / `void Mem_EraseTag(int tag)`

Bulk teardown by tag. Both ignore `RC_TAG_NONE`.

- `Mem_FreeTag(tag)`: clears every island with this tag (bump memory is
  reclaimed instantly; buffer/region metadata is cleared; locked islands
  are left untouched) and frees all managed-heap blocks with this tag
  (including fallback allocations from full islands).
- `Mem_EraseTag(tag)`: same selection, but wipes memory first: islands with
  this tag are wiped via `Mem_EraseIsland` (Store Queue zero on Dreamcast;
  locked islands are left untouched), and managed blocks are zeroed via
  `Mem_ZeroSQ` in batches before being freed. The wipe runs outside the
  allocator lock on Dreamcast so it does not stall interrupts/audio.

### Ownership queries

Snapshot queries used by malloc/free wrappers (no lock held):

- `int Mem_Owns(const void *ptr)` — pointer lies inside the ramcast pool.
- `int Mem_IsManaged(const void *ptr)` — pointer lies inside the managed
  heap ("System" island) address range.
- `int Mem_IsIslandPtr(const void *ptr)` — lies in the pool but outside the
  managed heap (island allocation/buffer data).
- `int Mem_IsReady(void)` — pool has been initialized.

## Memory Islands

Isolated arenas for subsystems (levels, renderers, audio). Each island is
carved from the pool with its header and 32-byte guards on both ends
(`0xDEADBEEF`). Bump allocation is O(1) with no per-block metadata.

### `ramcast_island_t Mem_CreateIsland(const char *name, size_t size, int tag, ramcast_type_t type)`

Carves a pool from remaining sequential pool space. `size` is rounded up to
32 bytes; `name` is truncated to 31 characters. Returns NULL if there is no
room, the size overflows, or the pool is uninitialized/unreservable. Calling
it before `Mem_Init` auto-initializes the pool.

### `void *Mem_IslandAlloc(ramcast_island_t island, size_t size)`

O(1) bump allocation, 32-byte aligned. Blocks cannot be freed individually;
reset the whole island instead. Returns NULL on invalid or locked islands.
Respects `used <= high <= size`: if the request does not fit (including
space reserved by high-end temporaries) it tries the island's fallback
chain (`Mem_SetFallback`) and otherwise returns NULL.

### `size_t Mem_IslandMark(ramcast_island_t island)` / `int Mem_IslandRelease(ramcast_island_t island, size_t mark)`

Mark/release for low scoped allocations.

- `Mem_IslandMark` returns the current `used` offset, or 0 for an invalid
  island.
- `Mem_IslandRelease` sets `used = mark`. `mark` must be 32-byte aligned and
  `<= island->high` (never overlaps active high-end temporaries); growing
  past `used` is allowed up to `high` but exposes uninitialized memory
  (caller owns zeroing). Returns 0 on success, -1 on invalid arguments or a
  locked island. The epoch advances, the island's buffer list is cleared
  (all STATIC buffer handles become invalid) and named regions are removed.
  If `mark == 0`, `buffer_mode` is reset.

### High-end temporaries

Temporary allocations from the top downward, without touching `used`, the
epoch or the named-buffer list; long-lived low data and transient workspace
can share one island:

```c
size_t mark = Mem_IslandHighMark(island);
void *tmp = Mem_IslandAllocHigh(island, 64 * 1024);
/* ... use tmp ... */
Mem_IslandHighRelease(island, mark); /* restores upper range */
```

- `size_t Mem_IslandHighMark(island)` — current upper boundary `high`
  (starts at `island->size`, decreases as high-end temporaries allocate), or
  0 for invalid island.
- `void *Mem_IslandAllocHigh(island, size)` — allocates 32-byte aligned
  `size` bytes by lowering `high`. Returns NULL if invalid, locked,
  overflows, or the gap between `used` and `high` is insufficient. Does not
  use fallback islands. Does not touch `used`, `epoch`, buffers or regions.
- `int Mem_IslandHighRelease(island, mark)` — restores `high` to a mark from
  `Mem_IslandHighMark` (LIFO/nested marks). Requires `mark` 32-byte aligned,
  `<= island->size`, `>= island->used` and `>= island->high`. Returns 0 on
  success, -1 on failure or a locked island. When the debug fill flag is
  active, the released range is filled with `0xDD`. Does not touch `used`,
  epoch, buffers or regions.

`Mem_ClearIsland`/`Mem_EraseIsland` reset both `used` and `high = size`.
Statistics count high-end temporaries as used (`used + (size - high)`).

### `void Mem_ClearIsland(ramcast_island_t island)` / `void Mem_EraseIsland(ramcast_island_t island)`

Resets an island in O(1): `used = 0`, `high = size`, increments `epoch`
(invalidating STATIC buffer handles), clears the buffer list and removes
the island's named regions.

- `Mem_ClearIsland` does not wipe memory.
- `Mem_EraseIsland` first wipes the whole data range with `Mem_ZeroSQ`
  (Store Queue on Dreamcast, memset on Linux), then resets it. On Dreamcast
  the wipe runs without holding the allocator lock.
- Both are no-ops on a locked island.

### `void Mem_SetFallback(ramcast_island_t primary, ramcast_island_t fallback)`

Links a fallback island used by `Mem_IslandAlloc` (and `Mem_AllocAdaptive`)
when `primary` is full. Pass `NULL` to clear. Self-fallback and cycles are
rejected with a warning; changes to a locked `primary` are ignored.

### `void Mem_DestroyIsland(ramcast_island_t island)`

Unlinks the island, clears its named regions, and clears fallback links in
other islands that point to it. Its buffer handles become invalid (island
magic is cleared). The managed-heap `"System"` island cannot be destroyed,
and a locked island is refused. Sequential pool space is reclaimed only
when this island is the most recently carved one (the bump floor can only
rewind); otherwise its carved bytes stay reserved for the allocator's
lifetime.

### `ramcast_island_t Mem_FindIsland(const char *name)`

Finds an island by exact name (e.g. `"System"` for the managed heap, to
anchor named regions over heap allocations). Returns NULL if not found.

### `void Mem_IslandLock(ramcast_island_t island)` / `void Mem_IslandUnlock(ramcast_island_t island)`

Locks the island against structural mutation: `Mem_IslandAlloc`,
`Mem_IslandAllocHigh`, `Mem_IslandRelease`, `Mem_IslandHighRelease`,
`Mem_ClearIsland`, `Mem_EraseIsland`, `Mem_DestroyIsland`, `Mem_SetFallback`
(primary) and STATIC buffer Create/Destroy/Resize are rejected or no-op
while locked. `Mem_AllocTagged`/`Mem_AllocAdaptive` treat a locked tag island
as unavailable (the former falls back to the managed heap). Existing buffers
and queries remain usable, DYNAMIC buffers are unaffected, and region
reporting metadata can still be created/updated. `Mem_IslandUnlock` clears
the lock.

## Named Buffers (Buffer API)

Named, taggable buffers stored inside an island (`RAMCAST_BUF_STATIC`) or
on the managed heap (`RAMCAST_BUF_DYNAMIC`). Handles are
`ramcast_buffer_t`; accessors on stale/invalid handles return NULL/0 and
mutators no-op (see contract notes below).

### `ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island, const char *name, size_t size, int tag)`

Creates a fixed-size STATIC buffer in `island`.
- Requires a valid, unlocked island, non-NULL `name`, `size > 0`.
- Header and data are 32-byte aligned; `name` is truncated to 31 chars.
- Fails (NULL) if the island is locked or has no room (`used`..`high`).
- Activates `buffer_mode` on the island on first creation.
- Destroying the last buffer reclaims its space (pop-last).

### `ramcast_buffer_t Mem_BufferCreateDynamic(const char *name, size_t initial_size, size_t max_size, int tag)`

Creates a resizable DYNAMIC buffer.
- Requires non-NULL `name`, `initial_size > 0`.
- Header comes from the Internal Island (recycled on destroy); data comes
  from the managed heap via the managed allocator, never from an island,
  even if `tag` names one.
- `max_size`: growth limit; 0 = unlimited.
- Returns NULL if the header or initial data cannot be allocated.

### Accessors

- `void *Mem_BufferData(ramcast_buffer_t buf)`
- `const char *Mem_BufferName(ramcast_buffer_t buf)`
- `size_t Mem_BufferSize(ramcast_buffer_t buf)` — logical size
- `size_t Mem_BufferCapacity(ramcast_buffer_t buf)` — usable capacity; for
  STATIC buffers excludes the debug canary tail
- `int Mem_BufferTag(ramcast_buffer_t buf)`
- `ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf)`
- `ramcast_island_t Mem_BufferIsland(ramcast_buffer_t buf)` — owning island,
  or NULL for DYNAMIC buffers

### Operations

- `void Mem_BufferLoad(buf, const void *data, size_t size)` — copies `size`
  bytes, clamped to `buf->size`; no-op if `data == NULL`.
- `void Mem_BufferZero(buf)` / `void Mem_BufferFill(buf, uint8_t val)` —
  fill the first `Mem_BufferSize()` bytes. Both use the fast memory helpers
  (SH4ZAM/Store Queue where applicable).
- `int Mem_BufferResize(buf, size_t new_size)` — returns 0 on success, -1
  on failure. `new_size == 0` is rejected.
  - DYNAMIC: resizes data with `Mem_Realloc`; fails if `max_size` is set
    and exceeded or realloc fails.
  - STATIC: fails if the island is locked; growing is only allowed when the
    buffer ends at the island's bump pointer (last buffer); shrinking is
    always allowed; respects `high`.
- `void Mem_BufferDestroy(buf)` — STATIC: no-op if the island is locked;
  unlinks the buffer and reclaims space if it is the last one. DYNAMIC:
  frees its managed data and recycles its header.

Buffer contract notes:

- After `Mem_ClearIsland`/`Mem_EraseIsland`/`Mem_IslandRelease`, STATIC
  handles are invalid: every accessor returns NULL/0 and operations no-op
  (epoch check). Handles are raw pointers into bump memory, so once a slot
  is reused a stale handle is indistinguishable from the new buffer — never
  touch a handle after clearing/resetting its island.
- `Mem_DestroyIsland` also invalidates buffer handles on that island.
- Plain `Mem_IslandAlloc` and buffers may be mixed in the same island;
  buffer enumeration follows the island's STATIC buffer list.
- `Mem_IslandAllocHigh`/`Mem_IslandHighRelease` do not bump the epoch:
  STATIC buffers below `high` stay valid while high-end temporaries are
  allocated and released. Buffer creation/resize respects `high`.

### Navigation and dumps

- `ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island)`
- `ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf)` — STATIC buffers
  only
- `ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name)`
- `int Mem_BufferCount(ramcast_island_t island)`
- `void Mem_DumpBuffers(ramcast_island_t island)` — prints an island's
  buffers via `RAMCAST_LOG` (compiled out in base builds unless
  `WITH_MEM_LOGGING=1`; debug companion always has logging enabled)
- `void Mem_DumpAllBuffers(void)` — all island buffers plus DYNAMIC buffers

## Named Regions (Region API)

Optional reporting metadata: tags sub-ranges of an island (for example
inside a buffer: `"leafs"`, `"faces"`, `"lightmap"`). Zero cost when unused
(nodes come from the Internal Island and are recycled on destroy).
Containment of `[base, base+size)` in the island is not validated at
runtime.

- `ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name, void *base, size_t size, int tag)` — returns NULL on invalid
  arguments (`island`/`base`/`name` NULL, `size == 0`, invalid island, or
  out of Internal Island space).
- `void Mem_RegionDestroy(ramcast_region_t region)`
- `void Mem_RegionClear(ramcast_island_t island)` — removes all regions of
  an island (called by `Mem_DestroyIsland`)
- `ramcast_region_t Mem_RegionCommit(void *ptr, size_t bytes)` — marks the
  span at `ptr` as in use. `used` is a high-water mark of the end offset
  within the containing region (clamped to the region end); returns the
  containing region or NULL if `ptr` is in none.
- `void Mem_RegionReset(ramcast_region_t region)` — sets `used = 0`
- `size_t Mem_RegionUsed(ramcast_region_t region)` — high-water bytes used
- `size_t Mem_RegionSize(ramcast_region_t region)` — region range size
- `const char *Mem_RegionName(ramcast_region_t region)`
- `ramcast_region_t Mem_RegionFirst(ramcast_island_t island)` /
  `ramcast_region_t Mem_RegionNext(ramcast_region_t region)` — iterate
  regions; `Next` keeps iterating regions of the same island.

Regions are also cleared automatically by `Mem_ClearIsland`,
`Mem_EraseIsland`, `Mem_IslandRelease` and `Mem_DestroyIsland`.

## Linker `--wrap` Interceptors (`libramcast_wrap_*`)

Optional library routing third-party `malloc/free/calloc/realloc/memalign`
through ramcast. It lives in a separate library so the base lib never
defines `__wrap_*` symbols and non-wrapped/sanitizer builds stay clean:

```makefile
LDFLAGS += -lramcast_wrap_pc -lramcast_pc -Wl,--wrap=malloc \
           -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc \
           -Wl,--wrap=memalign
```

- Do **not** add `--wrap=posix_memalign`: the Linux backend reserves its
  pool with it. `strdup`/`strndup` call `malloc` internally, so they need
  no separate wrapper.
- Before initialization (`!Mem_IsReady()`) and for foreign pointers
  (`!Mem_Owns(ptr)`), wrappers delegate to the real allocator.
- Island pointers: `__wrap_free` is a no-op; `__wrap_realloc` returns NULL
  and preserves the old pointer (mirrors `Mem_Realloc`).
- `__wrap_memalign`: handled by ramcast only for power-of-two alignments
  `<= 32`; larger or invalid alignments go to the real allocator.
- `__wrap_calloc` is overflow-checked.

### `void Mem_WrapSetTag(int tag)` / `int Mem_WrapGetTag(void)`

Tag for wrapped allocations (default `RC_TAG_NONE`). Prefer a managed-only
tag (no island owns it) if you expect wrapped blocks to be freed/realloced;
island-routed pointers have bump-allocation semantics.

### `void Mem_WrapSetFallback(Mem_WrapFallbackFn fn, void *ctx)` / `void Mem_WrapClearFallback(void)`

Embedder hook consulted before ramcast; return NULL to decline and use the
normal ramcast path. `zero == 1` on the calloc path (the returned block must
already be zeroed). `align` is 1 for malloc/calloc/realloc and the requested
alignment for memalign.

```c
typedef void *(*Mem_WrapFallbackFn)(size_t size, size_t align, int zero, void *ctx);
```

## Optimized Memory Operations

All `Mem_Set*`/`Mem_Copy*` functions return `dest` (memset/memcpy style).

### `void *Mem_Set(void *dest, int val, size_t size)`

memset wrapper. On Dreamcast with SH4ZAM, the aligned zero-fill case
(`val == 0`, 8-byte aligned `dest`, multiple-of-8 `size`) uses
`shz_memset8`; otherwise `memset`.

### `void *Mem_Set8(void *dest, uint8_t val, size_t count)`

Calls `Mem_Set(dest, (int)val, count)`.

### `void *Mem_Set16(void *dest, uint16_t val, size_t count)` / `void *Mem_Set32(void *dest, uint32_t val, size_t count)`

Typed fills with safe handling of misaligned destinations (byte-wise stream
instead of faulting on SH-4). Aligned 32-bit runs use the Store Queue path
on Dreamcast (`platform_mem_set32_sq`, head/tail handled in scalar code);
`Mem_Set16` packs to 32-bit calls when aligned.

### `void *Mem_Copy(void *dest, const void *src, size_t size)` / `void *Mem_Move(void *dest, const void *src, size_t size)`

Copy/move wrappers: `Mem_Copy` uses SH4ZAM `shz_memcpy` on Dreamcast when
enabled, else `memcpy`; `Mem_Move` uses `shz_memmove` (or `memmove_fast`
with `WITH_LIBFASTMEM`), else `memmove`. NULL `dest`/`src` returns `dest`.

### `void Mem_Zero(void *dest, size_t size)`

Inline helper: `Mem_Set(dest, 0, size)`.

### `void Mem_ZeroSQ(void *dest, size_t size)`

Zero via Store Queues on Dreamcast. Unaligned head and trailing bytes use
`memset`; an aligned 32-byte-multiple body of at least 64 bytes invalidates
cached lines when needed, runs KOS `sq_clr`, and drains with `sq_wait()`.
Smaller bodies fall back to `memset`. On Linux it is simply `memset` (so PC
runs do not exercise the SQ path).

### `void Mem_CopySQ(void *dest, const void *src, size_t size)`

Requires 32-byte-aligned `dest`, 8-byte-aligned `src` and a 32-byte-multiple
`size`; anything else falls back to `Mem_Copy`.
On Dreamcast with SH4ZAM: cacheable system RAM uses the cached
`shz_memcpy32` path; uncached/VRAM/TA destinations use the Store Queue
(`sq_lock` + `shz_sq_memcpy32` + `sq_unlock` + `sq_wait`). Without SH4ZAM,
cached destination lines are invalidated and KOS `sq_cpy` + `sq_wait` is
used. On Linux it falls back to `memcpy`.

## Statistics and Formatting

### `MemStats`

```c
typedef struct {
    size_t total_ram;            /* visible pool size (excludes Internal Island) */
    size_t total_used;           /* island used + high-end temps + managed payload */
    size_t total_free;           /* pool bytes still available to carve new islands */
    size_t total_islands;        /* active island count */
    size_t managed_used;         /* managed heap payload + headers */
    size_t managed_free;         /* managed heap free space */
    size_t total_reserved;       /* pool carved into islands (floor offset) */
    int    fragmentation_score;  /* 0..100, 100 = worst */
    size_t largest_free_block;   /* largest single free managed block */
} MemStats;
```

### `void Mem_Stats(FILE *out, int level)`

Prints a formatted report (pool, active islands, managed heap, fragmentation;
on Dreamcast also KOS/binary overhead). `out == NULL` uses stdout; `level`
is currently ignored. Before initialization it prints a short message.

### `void Mem_GetStats(MemStats *stats)` / `void Mem_GetTagStats(MemStats *stats, int tag)`

`Mem_GetStats` fills the global counters. `Mem_GetTagStats` scopes them to a
tag: sums matching islands (`total_ram` = island sizes, `total_used` = their
used + high-end temporaries) and matching managed-heap blocks.

Notes on `Mem_GetStats`: `total_reserved` counts pool space consumed by the
carving floor (island headers, guards, used space and gaps); reserved-but-
unused island space is neither used nor free, so `total_used + total_free`
does not generally equal `total_ram`. `largest_free_block` is the largest
single free managed block; `fragmentation_score` is
`(1 - largest_free_block / managed_free) * 100` when both are non-zero.

### `void Mem_DumpMap(void)`

Platform memory map: on Dreamcast prints a 128 KB-per-cell physical RAM grid
(binary/KOS heap/islands/managed/free/stack); on Linux logs that physical
map visualization is disabled.

### `void Mem_DumpTag(int tag, size_t min_size)`

Prints managed-heap blocks with matching `tag` and `size >= min_size` to
stdout (address, size, first 8 bytes). Runs unconditionally, not gated by
`RAMCAST_LOG`.

### `size_t Mem_GetTotalRAM(void)`

Total RAM available to the allocator: on Dreamcast `_arch_mem_top -
RAMCAST_RAM_BASE` (hardware RAM top, including RAM mods); on Linux the
initialized pool size, or a 32 MB fallback before initialization.

### `const char *mem_format_size(size_t bytes)` / `const char *ramcast_format_size(size_t bytes)`

Formats a byte count as `B`, `KB` or `MB` using four rotating static
buffers (not thread-safe; copy the result if you need to retain it).
`ramcast_format_size` is an alias.

## Guard / Canary

### `int Mem_CheckGuards(ramcast_island_t island)`

Verifies the island's 32-byte start/end `0xDEADBEEF` guards. Returns **1 if
OK**, **0 if corrupted** (invalid island also returns 1).

### `int Mem_CheckAllGuards(void)`

Checks every island and returns the **number of islands with corrupted
guards** (0 = all OK).

### `void Mem_Check(const char *label)`

Full managed-heap integrity check: walks the block list validating magic,
sentinel, prev/next linkage, then verifies canaries. On corruption logs and
aborts (`RAMCAST_ERROR(1)`).

### `int Mem_VerifyCanaries(const char *label)`

Scans un-freed managed-heap blocks and valid STATIC buffer payloads for
dead canaries and returns the count of corrupt ones. Requires the debug
companion's canary flag; with the base library it always returns 0.
(STATIC buffer canaries are also verified on buffer destroy.)

## Debug Companion (`libramcast_debug`)

Activated at link time:

```makefile
LDFLAGS += -Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc
```

The base library provides weak no-op stubs for all internal hooks and for
public `Mem_DebugSnapshot`. The other `Mem_Debug*`/`Mem_SetDebug*` functions
require linking `libramcast_debug`. The debug library always builds with
`WITH_MEM_LOGGING=1` and initializes with all four `RAMCAST_DBG_*` flags
enabled. The leak tracker needs `RAMCAST_INTERNAL_KB=512` (or equivalent)
for the full 8192-entry table; smaller islands reduce the power-of-two table
size with a warning, and if the tracker cannot fit at all the leak report
says tracking is DISABLED (never "no leaks").

### Log levels

```c
#define RC_DBG_NONE  0
#define RC_DBG_ERROR 1
#define RC_DBG_WARN  2
#define RC_DBG_INFO  3
#define RC_DBG_TRACE 4
```

Default level is `RC_DBG_WARN`; messages above the current level are
suppressed.

### `void Mem_SetDebugLevel(int level)`

Sets the runtime log level (clamped to `RC_DBG_NONE..RC_DBG_TRACE`).

### `void Mem_SetDebugOutput(uint32_t flags)`

Selects output destinations (default `RC_DBG_OUT_SERIAL`):

```c
#define RC_DBG_OUT_SERIAL 0x01  /* RAMCAST_PRINTF: printf on PC, dbgio on DC */
#define RC_DBG_OUT_FILE   0x02  /* file via Mem_SetDebugFile (append mode) */
#define RC_DBG_OUT_BOTH   0x03
```

### `void Mem_SetDebugFile(const char *path)`

Sets the log file path used when `RC_DBG_OUT_FILE` is enabled. The path is
stored by pointer (keep it alive); file output is skipped while it is NULL.

### `void Mem_SetDebugCallback(void (*fn)(int level, const char *msg))`

Installs a callback invoked for every emitted message (including raw
messages), independent of output flags. The `level` argument is currently
always 0. Pass NULL to remove.

### `void Mem_DebugCheck(void)`

Full heap integrity scan with logging; calls `Mem_Check()` (aborts on
corruption).

### `void Mem_DebugLeakReport(void)`

Lists unfreed tracked allocations with tag, size and recorded `file:line`.
Uses an internal table sized to the Internal Island (up to 8192 entries at
`RAMCAST_INTERNAL_KB=512`). Reports "DISABLED" if no table is available and
"No leaks detected" only for an empty tracker.

### `void Mem_DebugCanaryReport(void)`

Scans managed-heap blocks and valid STATIC buffer payloads for dead
canaries and logs a summary.

### `void Mem_DebugCrashDump(void)`

Writes a post-mortem dump to the debug log: pool/floor usage, island list
(tag/type/used/capacity), managed-heap summary, block counts, fragmentation.

### `void Mem_DebugSnapshot(const char *path)`

Writes a binary metadata snapshot for offline inspection: `"RCMP"` magic,
version 1, five sections (pool, internal island, islands, buffers, managed
heap bounds). Contains layout metadata only — no heap/island memory
contents. Uses stdio `fopen("wb")`; logs an error and returns if the file
cannot be opened. Base library provides a weak no-op stub.

### Debug state (`ramcast_dbg_flags`)

Internal bitmask enabled by the debug companion's lifecycle init:

| Feature | Flag | Description |
|---|---|---|
| Canary | `RAMCAST_DBG_CANARY` (0x01) | `0xDEADCAFE` at end of managed allocations/buffer data; verified on free/check |
| Fill | `RAMCAST_DBG_FILL` (0x02) | `0xCD` on alloc, `0xFA` on free, `0xDD` on high-range release |
| Track | `RAMCAST_DBG_TRACK` (0x04) | Records alloc/free/realloc with `__FILE__:__LINE__` |
| Logging | `RAMCAST_DBG_LOGGING` (0x08) | Level-filtered logging |

All are enabled when `libramcast_debug` is linked. There is no public
per-flag setter; `Mem_SetDebugLevel`/`Mem_SetDebugOutput`/`Mem_SetDebugFile`/
`Mem_SetDebugCallback` configure logging only. Internal code can mask
`ramcast_dbg_flags` directly.
