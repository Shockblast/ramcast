# AGENTS.md — AI Guide for ramcast

## Overview

**ramcast** is a memory manager for **Sega Dreamcast** (SH-4 CPU). MIT license. Author: Daniel Espinosa (Shockblast). Used in the Quake 2 port (Makroncast).

- **Language:** C99/C11 with GNU extensions (`__attribute__`, `__builtin_expect`)
- **Store Queues / cache:** Dreamcast SQ goes through KOS `<dc/sq.h>` (`sq_lock`/`sq_unlock`/`sq_wait`/`sq_clr`/`sq_cpy`/`sq_set32`) and SH4ZAM `shz_sq_memcpy32`/`shz_memcpy32` + KOS cache helpers; no direct QACR/SQ0 poking.
- **Build:** GNU Make + `./ramcast` script (runs make on the host or in the configured podman container; see `config.sh`)
- **Testing:** self-contained C programs with `assert()` (no external framework); PC tests also run under ASan/UBSan via `make test_asan_pc`
- **Dual-target:** Dreamcast (real hardware/emulator; stock 16 MB or 32 MB RAM-modded, pool auto-sized) + Linux (64-bit and 32-bit, for GDB and sanitizers)

**Main purpose:** Replace `malloc`/`free` in a game with a tagged managed heap plus pre-carved memory pools ("Islands") that allocate with an O(1) bump pointer and reset in one call. On Dreamcast, zeroing and non-cached copies go through the SH-4 **Store Queue** (32-byte bursts) and SH4ZAM.

## Build

**Recommended entry point:** `./ramcast pc` (builds the 64-bit Linux base library + debug companion; defaults `RAMCAST_INTERNAL_KB=512` for its commands).

**Main `make` targets:**

| Command | Description |
|---|---|
| `make pc` | Base + wrap libraries, Linux 64-bit → `lib/libramcast_pc.a`, `lib/libramcast_wrap_pc.a` |
| `make debug_pc` | Base + wrap + debug companion → adds `lib/libramcast_debug_pc.a` |
| `make test_pc` | Build and run PC tests |
| `make test_asan_pc` | Build and run PC tests + debug test with ASan/UBSan |
| `make test_wrap_pc` | Build and run the `--wrap` interceptor test |
| `make test_debug_pc` | Build and run debug companion tests |
| `make test_pc32` / `make test_debug_pc32` | 32-bit PC variants (`-m32`) |
| `make demo_pc` / `make demo_pc32` | Build and run demo |
| `make dc` / `make debug_dc` | Dreamcast base (+ wrap) / + debug companion (requires KOS) |
| `make test` | Build Dreamcast test binaries (`bin/dreamcast/*.elf` + `*.bin`) |
| `make test-bin` | Rebuild just the Dreamcast `.bin` binaries |
| `make config` / `make check` | Show current configuration / verify toolchain |
| `make clean` | Remove `build/`, `bin/`, `lib/` (plus stray `*.elf`/`*.bin`/`*.a`) |

`./ramcast` wraps the common ones: `pc`, `pc32`, `dc`, `test`, `test-pc`, `test-pc32`, `debug-test-pc`, `debug-test-pc32`, `demo-pc`, `demo-pc32`, `example`, `all`, `install*`, `uninstall*`, `clean`, `check`, `config`, `run <file.elf>`. Options: `--internal-kb N`, `--debug`, `--verbose`. `--debug` sets `BUILD=debug` (`-O0 -g`) and forces a rebuild of the affected artifacts (build flags are not tracked as dependencies).

**`config.mk` flags** (copy from `config.mk.example`):

| Flag | Default | Description |
|---|---|---|
| `BUILD` | `release` | `release` (`-O2 -DNDEBUG`) or `debug` (`-O0 -g`) |
| `USE_SH4ZAM` | `yes` | SH4ZAM memcpy on Dreamcast |
| `WITH_MEM_LOGGING` | `no` | Compile `RAMCAST_LOG()` diagnostics into the base library (OOM/fallback/guard warnings; no level filtering; debug companion always enables logging) |
| `RAMCAST_INTERNAL_KB` | `8` | Internal island size in KB. The debug tracker needs 512+ (~320 KB on PC64, ~192 KB on Dreamcast) and adapts to fewer buckets if smaller; `./ramcast pc`/`pc32`/`debug-test-*` default to 512 and force a rebuild |

**PC:** builds with `gcc` (native). **PC 32-bit:** `make pc32`, `make debug_pc32` (`-m32`). **Dreamcast:** `sh-elf-gcc` via KOS.

The debug companion **always** builds with `WITH_MEM_LOGGING=1` (forced in the Makefile debug rules).

**KOS sysroot (modern KOS ≥ 2.2.3):** `make install_dreamcast` installs into `$(KOS_SYSROOT)/lib` + `$(KOS_SYSROOT)/include/ramcast` (falling back to the addons tree when `KOS_SYSROOT` is unset). SH4ZAM is **linked** (`-lsh4zam` from the sysroot, kos-ports build), not embedded. Consumers of `libramcast_dc.a` must also link `-lsh4zam` (Makroncast already does).

## Code structure

```
include/ramcast/
  ramcast.h              → master public header (includes everything; users include <ramcast/ramcast.h>)
  memory.h               → public API: Mem_Alloc, Mem_Free, Mem_CreateIsland, buffers, regions, etc.
  ramcast_debug.h        → debug companion public API + internal hook declarations
  wrap.h                 → optional --wrap interceptor API (tag/fallback config)
  internal/              → internal headers (types, cache, canary, lock, io, audit, config, file, time)
    buffer.h             → struct ramcast_buffer_s, buffer types
  dreamcast/internal/    → Dreamcast-specific headers (SH-4, 32B cache, IRQ lock, io)
  linux/internal/        → Linux-specific headers (pthread lock, emulated cache, io)
src/
  core.c                 → global state + Mem_Init + Internal Island (configurable, default 8 KB)
  island.c               → island create/alloc/clear/erase/destroy + lock + guards + mark/high alloc/fallback
  managed.c              → managed heap: alloc/free/realloc/tags (doubly-linked free-list, first-fit)
  buffer.c               → named buffer API (STATIC/DYNAMIC)
  region.c               → named region API (reporting metadata)
  audit.c                → pool audit + guard read/write helpers (base library guards)
  stats.c                → Mem_Stats, Mem_DumpMap, Mem_Check (full integrity), Mem_VerifyCanaries
  debug_stubs.c          → weak no-op stubs for all debug hooks + Mem_DebugSnapshot
  wrap/ramcast_wrap.c    → optional linker --wrap interceptors (libramcast_wrap_*; tag + fallback hook)
  debug/                 → strong debug companion implementations
    debug.c              → lifecycle hooks + Mem_SetDebug* / Mem_Debug* public API
    log.c                → logging system (levels, multiple outputs, callback)
    canary.c             → canary write/verify/report
    guard.c              → guard verify logging + fill patterns (0xCD/0xFA)
    track.c              → alloc/free tracking (up to 8192-bucket hash table, sized to fit Internal Island)
    crash.c              → post-mortem crash dump
    snapshot.c           → Mem_DebugSnapshot: binary metadata snapshot (stdio)
    debug_internal.h     → internal debug declarations (DEBUG_TRACKER_BUCKETS, tracker struct)
  platform/
    platform.h           → platform function prototypes
    dispatch.c           → platform_* routing → dc_* or linux_* (#if defined PLATFORM_*)
    dreamcast/           → mem.c (sbrk), sq.c (KOS dc/sq.h + sh4zam), stats.c
    linux/               → mem.c (posix_memalign, 32 MB default), mutex.c, sq.c (fallbacks), stats.c
tests/                   → multiplatform tests + PC-only tests (test_threads, test_wrap)
tests/dreamcast/         → Dreamcast-only tests + screen.h console helper
examples/demo.c          → demo of all features
docs/API.md              → API reference
docs/PORTING.md          → guide for porting to new platforms
```

## Conventions

**Naming:**
- Public API: `Mem_*` (e.g. `Mem_Alloc`, `Mem_CreateIsland`)
- Types: `ramcast_*_t` (e.g. `ramcast_island_t`, `ramcast_block_t`)
- Internal structs: `ramcast_*_s` (e.g. `ramcast_island_s`)
- Constants: `RAMCAST_*` (macros), `RC_*` (public aliases), `RC_TAG_*`
- Internal platform functions: `dc_*` (Dreamcast), `linux_*` (Linux)
- Dispatch: `platform_*` (e.g. `platform_mem_reserve`)
- Internal debug: `ramcast_debug_*`
- Files: `snake_case.c`
- Include guards: `RAMCAST_<PATH>_H`

**Code:**
- Mandatory 32-byte alignment (`RAMCAST_ALIGNAS_SIZE(32)`)
- Branch prediction: `RAMCAST_LIKELY(x)`, `RAMCAST_UNLIKELY(x)` → `__builtin_expect`
- Attributes: `RAMCAST_ATTR_HOT`, `RAMCAST_ATTR_COLD`, `RAMCAST_ATTR_MALLOC`, `RAMCAST_ATTR_NORETURN`
- Inline: `RAMCAST_INLINE` for static inline functions
- Sizes: `RAMCAST_KB(x)`, `RAMCAST_MB(x)`

**User include:** only `#include <ramcast/ramcast.h>`. Internal headers must not be used directly.

**Auto-init:** managed and island allocation entry points call `Mem_Init(&(MemConfig){0})` automatically if the pool is not initialized.

## Architectural patterns

### 1. Weak/Strong Override (Debug Companion)
- **Base library** (`src/debug_stubs.c`): defines all debug hooks as `__attribute__((weak))` no-ops, plus public `Mem_DebugSnapshot`
- **Debug companion** (`src/debug/*.c`): defines strong implementations that override the stubs at link time
- **Result:** zero overhead when the debug lib is not linked. Overhead only for those who link `-lramcast_debug`

### 2. Platform Dispatch
- `src/platform/dispatch.c` uses `#if defined(PLATFORM_DREAMCAST)` / `PLATFORM_LINUX` to route to the right implementation
- Each platform has its own directory with implementations

### 3. Head/Body/Tail (SQ Operations)
- SQ operations require 32-byte alignment
- Unaligned leading part (head) → standard ops
- Aligned body (body) → SQ bursts
- Unaligned trailing part (tail) → standard ops
- On Dreamcast, cacheable destination copies use SH4ZAM's cached path instead of SQ; Linux falls back to memset/memcpy
- `Mem_Set16`/`Mem_Set32` use SQ for aligned buffers

### 4. Magic/Sentinel/Guard (Corruption Detection)
- Every managed block has `RAMCAST_BLOCK_MAGIC` (0x4D454D42) and `RAMCAST_BLOCK_SENTINEL` (0xDEADBEEF)
- Islands have header/end guards filled with `RAMCAST_GUARD_PATTERN` (0xDEADBEEF) by the **base library** (`audit.c` + `island.c`), independent of the debug companion
- Canary: `RAMCAST_CANARY_VALUE` (0xDEADCAFE, 4 bytes) at the end of managed allocations/buffer data, only with the debug companion
- `Mem_Check(label)` verifies magic, sentinel, canary and linkage; `Mem_VerifyCanaries(label)` scans managed-heap blocks and valid STATIC buffer payloads and returns the number of corrupt canaries

### 5. Doubly-linked Free-list + First-fit
- Managed heap uses a doubly-linked list
- First-fit for allocation by default; `RAMCAST_NEXT_FIT` build flag enables the hybrid roving-cursor search (`ramcast_alloc_cursor`)
- Coalescing of adjacent free blocks on free

### 6. Recursive Lock
- Internal debug functions may call public API that also locks
- Solution: recursive mutex on Linux (pthread), IRQ-depth counter on Dreamcast
- On Dreamcast the lock disables interrupts: never call `Mem_*` from an ISR

## Global State

Defined in `src/core.c`, declared in `include/ramcast/internal/types.h`:

```c
extern uint8_t *ramcast_pool;                 // raw memory pool
extern size_t ramcast_pool_total;             // total pool size
extern uint8_t *ramcast_current_floor;        // bump pointer for island carving
extern uint8_t *ramcast_internal_base;        // start of Internal Island
extern size_t ramcast_internal_used;          // bytes used in Internal Island
extern size_t ramcast_internal_size;          // carved Internal Island size
extern struct ramcast_island_s *ramcast_island_head;  // island linked list
extern struct ramcast_island_s *ramcast_island_tail;
extern ramcast_block_t *ramcast_fast_head;    // managed heap free-list head
extern ramcast_block_t *ramcast_alloc_cursor; // next-fit roving cursor (only under RAMCAST_NEXT_FIT)
extern uint8_t *ramcast_managed_heap_end;     // end of the System island
extern size_t ramcast_stack_margin;           // margin between pool and stack
extern struct ramcast_region_s *ramcast_region_head;  // named region list
extern int ramcast_dbg_flags;                 // bitmask of active debug features
```

`ramcast_dbg_flags` is 0 until the debug companion's lifecycle init sets all flags:
`RAMCAST_DBG_CANARY` (0x01), `RAMCAST_DBG_FILL` (0x02), `RAMCAST_DBG_TRACK` (0x04), `RAMCAST_DBG_LOGGING` (0x08).

## Debug Companion — Full Architecture

### How it works

The base library (`libramcast_pc.a`) contains **weak stubs** in `src/debug_stubs.c` for all internal debug hooks (plus public `Mem_DebugSnapshot`). They are no-ops with `__attribute__((weak))`. When `libramcast_debug_pc.a` is linked (with `--whole-archive`), its strong implementations override the stubs. This allows **zero overhead when debug is not used** and **maximum instrumentation when needed**.

### How to link

```makefile
# Debug enabled (order matters: debug lib first with --whole-archive)
LDFLAGS += -Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc -pthread

# No debug (base only)
LDFLAGS += -lramcast_pc -pthread
```

### Components

| Component | File | Flag | Description |
|---|---|---|---|
| **Logging** | `src/debug/log.c` | `RAMCAST_DBG_LOGGING` (0x08) | Levels `RC_DBG_NONE`→`RC_DBG_TRACE`, serial/file/callback output |
| **Canary** | `src/debug/canary.c` | `RAMCAST_DBG_CANARY` (0x01) | Writes `0xDEADCAFE` at the end of managed allocations/buffer data; verified on free, `Mem_DebugCheck`, and global scans (`Mem_VerifyCanaries` covers managed blocks + STATIC buffers) |
| **Fill patterns** | `src/debug/guard.c` | `RAMCAST_DBG_FILL` (0x02) | `0xCD` on alloc (detects uninitialized reads), `0xFA` on free (detects use-after-free) |
| **Tracker** | `src/debug/track.c` | `RAMCAST_DBG_TRACK` (0x04) | Up to 8192-bucket hash table (shrinks to fit the Internal Island), records alloc/free/realloc with `__FILE__:__LINE__` for leak detection |
| **Guard** | base: `src/audit.c` + `src/island.c`; debug: `src/debug/guard.c` | always in base library | Base writes/checks island guards; debug hook logs corrupt guards |
| **Crash dump** | `src/debug/crash.c` | (always when linked) | Post-mortem pool/island/heap dump written to the log |
| **Snapshot** | `src/debug/snapshot.c` | (always when linked) | `Mem_DebugSnapshot`: binary metadata snapshot (pool/islands/buffers/managed layout, no memory contents) |

### Debug companion public API

```c
void Mem_SetDebugLevel(int level);                    // levels: RC_DBG_NONE..RC_DBG_TRACE
void Mem_SetDebugOutput(uint32_t flags);              // RC_DBG_OUT_SERIAL, RC_DBG_OUT_FILE, RC_DBG_OUT_BOTH
void Mem_SetDebugFile(const char *path);              // log file path
void Mem_SetDebugCallback(void (*fn)(int, const char*)); // custom callback

void Mem_DebugCheck(void);           // full heap integrity scan + logging
void Mem_DebugLeakReport(void);      // lists un-freed allocs with file:line
void Mem_DebugCanaryReport(void);    // reports corrupted canaries
void Mem_DebugCrashDump(void);       // full snapshot: pool, islands, heap
void Mem_DebugSnapshot(const char *path); // binary metadata snapshot (weak no-op if base only)
```

### Weak stubs (defined in `src/debug_stubs.c`)

Each internal hook has its weak stub. When adding a new debug feature:
1. Add a weak stub in `src/debug_stubs.c`
2. Implement the strong function in `src/debug/`
3. Call the hook from the relevant point in the base library

Available stubs (all `__attribute__((weak))`):

| Stub | Purpose |
|---|---|
| `ramcast_debug_log(level, file, line, fmt, ...)` | Generic leveled log |
| `ramcast_debug_panic(file, line, msg)` | Abort with message |
| `ramcast_debug_canary_set(user_data, alloc_size)` | Write canary at end of alloc |
| `ramcast_debug_canary_verify(user_data, alloc_size)` | Verify canary; returns 1=OK, 0=corrupt |
| `ramcast_debug_guard_set(addr, count)` | Guard write hook (base library already writes guards in `audit.c`; hook is a no-op) |
| `ramcast_debug_guard_verify(addr, count, island, side)` | Verify guard and log on mismatch; returns 1=OK, 0=corrupt |
| `ramcast_debug_track_alloc(ptr, size, tag, file, line)` | Record alloc |
| `ramcast_debug_track_free(ptr)` | Record free |
| `ramcast_debug_track_resize(ptr, size)` | Update tracked block size after realloc/resize |
| `ramcast_debug_leak_dump()` | Dump leaks |
| `ramcast_debug_fill_init(ptr, size)` | Fill 0xCD |
| `ramcast_debug_fill_dead(ptr, size)` | Fill 0xFA |
| `ramcast_debug_lifecycle_init()` | Initialize debug companion |
| `ramcast_debug_lifecycle_shutdown()` | Shut down debug companion |
| `ramcast_debug_crash_dump(trigger)` | Post-mortem crash dump |
| `Mem_DebugSnapshot(path)` | Public API weak no-op; strong version in `src/debug/snapshot.c` |

### Lifecycle

1. `Mem_Init` → `ramcast_debug_lifecycle_init()` → sets all `ramcast_dbg_flags`, initializes tracker, log, etc.
2. Managed allocs (and STATIC buffer data creation) → fill `0xCD` + canary + `track_alloc()`
3. `Mem_Free` / buffer destroy → `canary_verify()` + `track_free()` + fill `0xFA` (+ resize paths update canary/tracker)
4. At program end → `ramcast_debug_lifecycle_shutdown()` → leak dump. On Linux this is registered via `atexit()` at init; on Dreamcast call it explicitly before exit if you want the dump.

If the Internal Island is too small for all tracker buckets, the tracker adapts to fewer buckets and logs a warning (it never silently appears empty).

## Testing

**No external framework.** Each test is a self-contained C program with `main()` using `assert()` (some use a local `CHECK` macro).

**Multiplatform tests** (build on PC and Dreamcast, `TEST_SRCS`):
`test_ramcast.c`, `test_alignment.c`, `test_islands.c`, `test_stress.c`, `test_bench.c`, `test_erase.c`, `test_external_pressure.c`, `test_stack_config.c`, `test_sq_unaligned.c`, `test_buffers.c`

**PC-only tests** (`PC_ONLY_TEST_SRCS`):
`test_threads.c` (pthreads) — in `test_pc`; `test_wrap.c` — not in `test_pc`, built/run by `make test_wrap_pc` (needs `libramcast_wrap_pc.a` + `--wrap` flags)

**Dreamcast-only tests** (require KOS, `DC_TEST_SRCS`):
`tests/dreamcast/test_sq_bench.c`, `test_sq_stress.c`, `test_kos_coexistence.c`, `test_hw_smoke.c`, `test_hello.c`, `test_heap_bench.c`, `test_screenonly.c` (console helper: `tests/dreamcast/screen.h`)

**Debug companion test:** `test_debug.c` → `make test_debug_pc` / `make test_debug_pc32` (also run under ASan by `make test_asan_pc`)

**Test verdicts:**
- Exit code 0 = pass
- On PC, tests return from `main` on Linux
- On Dreamcast, tests draw the verdict on screen via `screen_verdict()`/`screen_halt()` after `screen_init()` and hold it until reset
- On PC builds a timeout (124) is a **FAIL** (a hang is a hang) — the Makefile enforces this
- Any other exit code = fail

**Run tests:** `make test_pc` (64-bit PC), `make test_pc32`, `make test_asan_pc` (ASan/UBSan), `make test_debug_pc`, `make test_wrap_pc`, `make test` (Dreamcast binaries).

**On-device (Dreamshell):** use the `.bin` files from `make test-bin` / `./ramcast all`, not `.elf` (Dreamshell's file manager runs `.elf` in-process inside itself; `.bin` via `exec -b`/`arch_exec` takes over the machine). See README's Dreamshell note.

## Buffer API (Named Buffers)

Named-buffer abstraction over islands and the managed heap.

**Main API:**
```c
/* STATIC: island-backed, bump alloc */
ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island, const char *name,
                                   size_t size, int tag);
/* DYNAMIC: managed-heap-backed, resizable with max_size */
ramcast_buffer_t Mem_BufferCreateDynamic(const char *name, size_t initial_size,
                                          size_t max_size, int tag);

void *Mem_BufferData(ramcast_buffer_t buf);
const char *Mem_BufferName(ramcast_buffer_t buf);
size_t Mem_BufferSize(ramcast_buffer_t buf);
size_t Mem_BufferCapacity(ramcast_buffer_t buf);
int Mem_BufferTag(ramcast_buffer_t buf);
ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf);
ramcast_island_t Mem_BufferIsland(ramcast_buffer_t buf);

void Mem_BufferLoad(ramcast_buffer_t buf, const void *data, size_t size);
void Mem_BufferZero(ramcast_buffer_t buf);
void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val);
int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size);  /* DYNAMIC or last STATIC only */
void Mem_BufferDestroy(ramcast_buffer_t buf);

/* Navigation / dumps */
ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island);
ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf);
ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name);
int Mem_BufferCount(ramcast_island_t island);
void Mem_DumpBuffers(ramcast_island_t island);
void Mem_DumpAllBuffers(void);

/* Runtime island control */
void Mem_IslandLock(ramcast_island_t island);
void Mem_IslandUnlock(ramcast_island_t island);
```

**Structure:**
- `ramcast_buffer_s`: inline header (~128 B on PC64, ~96 B on 32-bit; fields: name, data, size, capacity, max_size, tag, next, epoch, type, island, magic), 32B-aligned
- STATIC: header + data inline in the island (bump). POP-LAST: destroying the last buffer reclaims space
- DYNAMIC: header in the Internal Island, data in the managed heap via `Mem_AllocTagged`
- Epoch: each island has a counter. On Clear/Erase/Release, `epoch++` and inherited buffers are invalidated: accessors return NULL/0 and operations no-op until the slot is reused
- `Mem_IslandLock` freezes the island: blocks `Mem_IslandAlloc`/`Mem_IslandAllocHigh`/`Mem_IslandRelease`/`Mem_IslandHighRelease`/`Mem_ClearIsland`/`Mem_EraseIsland`/`Mem_DestroyIsland`/`Mem_SetFallback` and STATIC buffer Create/Destroy/Resize (DYNAMIC buffers and queries/region metadata are unaffected)

**Island fields relevant to buffers:**
- `buffer_mode` (0/1): set when the first buffer is created. If 1, the island holds buffers
- `locked` (0/1): set by `Mem_IslandLock`; freezes island mutations (alloc/reset/destroy/buffer changes/fallback changes)
- `epoch` (uint32_t): counter for invalidation on Clear/Erase/Release

## Named Regions (Reporting Metadata)

Optional hierarchical breakdown of island ranges; zero cost unless the app creates regions (stored in the Internal Island). Containment is not validated at runtime.

```c
ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name,
                                  void *base, size_t size, int tag);
void Mem_RegionDestroy(ramcast_region_t region);
void Mem_RegionClear(ramcast_island_t island);
ramcast_region_t Mem_RegionCommit(void *ptr, size_t bytes); /* raises used high-water mark */
void Mem_RegionReset(ramcast_region_t region);
size_t Mem_RegionUsed(ramcast_region_t region);
size_t Mem_RegionSize(ramcast_region_t region);
const char *Mem_RegionName(ramcast_region_t region);
ramcast_region_t Mem_RegionFirst(ramcast_island_t island);
ramcast_region_t Mem_RegionNext(ramcast_region_t region);
```

Regions are cleared automatically by `Mem_ClearIsland`, `Mem_EraseIsland`, `Mem_IslandRelease` and `Mem_DestroyIsland`.

## Wrap Interceptors (optional, `libramcast_wrap_*`)

Routes third-party `malloc/free/calloc/realloc/memalign` through ramcast without forcing every embedder into wrapped mode (separate library, so Valgrind/ASan builds stay clean).

```makefile
LDFLAGS += -lramcast_wrap_pc -lramcast_pc -Wl,--wrap=malloc \
           -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=memalign
```

- Do **not** wrap `posix_memalign` (Linux backend uses it to reserve the pool)
- Before init (`!Mem_IsReady()`) and foreign pointers (`!Mem_Owns(ptr)`) fall through to the real allocator
- Island pointers: `__wrap_free` is a no-op, `__wrap_realloc` returns NULL and preserves the old pointer
- `Mem_WrapSetTag(int tag)` / `Mem_WrapGetTag()` — tag for wrapped allocations (prefer a managed-only tag)
- `Mem_WrapSetFallback(fn, ctx)` / `Mem_WrapClearFallback()` — hook consulted BEFORE ramcast; `zero=1` on calloc path, return NULL to decline

## Internal Island

Carved from the top of the audited pool on every `Mem_Init`. Size is configurable
via `RAMCAST_INTERNAL_KB` (default 8, 512+ for debug companion sessions).
Used by:
- Debug companion: tracker hash table, tracker nodes, debug state
- DYNAMIC buffer headers: via `ramcast_internal_alloc(size, align)`
- Named region structs (`ramcast_region_s`)

## Guides for common tasks

### Adding a new public function

1. Declare it in `include/ramcast/memory.h` with the `Mem_*` prefix
2. If it needs attributes: `RAMCAST_ATTR_MALLOC`, `RAMCAST_ATTR_HOT`, etc.
3. Implement it in the matching `.c` (`managed.c`, `island.c`, `stats.c`, etc.)
4. If it has a tagged variant, name it `Mem_*Tagged()`
5. Document it in `docs/API.md`
6. Add an `RC_*` alias if relevant in `include/ramcast/internal/types.h`

### Adding a new debug function

1. Add a weak stub in `src/debug_stubs.c` with `__attribute__((weak))` (required for public debug functions too, e.g. `Mem_DebugSnapshot`)
2. Add the declaration in `include/ramcast/ramcast_debug.h`
3. Implement the strong version in `src/debug/` (create a new `.c` if needed)
4. If it is a new `.c`, add it to `DEBUG_OBJS` in the `Makefile`
5. Call the hook from the relevant point in the base library

### Adding a new test

1. Create `tests/test_name.c` with `main()` and use `assert()` for checks
2. Print PASS/FAIL at the end
3. On PC: `#ifdef PLATFORM_LINUX` → `return 0;` at the end
4. On Dreamcast: `#define printf tprintf`, `screen_init()` at start; at end `screen_verdict(1, "test_name"); screen_halt();` (see existing tests / `tests/dreamcast/screen.h`)
5. If multiplatform: add to `TEST_SRCS` in the Makefile
6. If Dreamcast-only: add to `DC_TEST_SRCS` in the Makefile
7. If PC-only: add to `PC_ONLY_TEST_SRCS` (or a dedicated rule if it needs extra libs, like `test_wrap.c`)
8. Run with `make test_pc` (and `make test_asan_pc` for sanitizer coverage)

### Porting to a new platform

See `docs/PORTING.md`. In short:
1. Create `include/ramcast/<platform>/internal/` (cache.h, lock.h, io.h, time.h, file.h)
2. Create `src/platform/<platform>/` (mem.c, sq.c, stats.c, plus lock/mutex implementation as needed)
3. Add `PLATFORM_<NAME>` in `platform.h`/`dispatch.c` and handle it in the `#if defined(...)` branches
4. Add a `LIB_C_OBJS_PLATFORM_<NAME>` variable and wire it into `OBJS_*` and the CFLAGS in the Makefile

### Switching between release/debug builds

```bash
make pc BUILD=debug        # PC with -O0 -g
make test_pc BUILD=debug   # tests with debug symbols
```

(Changing `RAMCAST_INTERNAL_KB` or `BUILD` does not update file mtimes: clean the affected objects, or use `./ramcast` which forces a rebuild when passing `--internal-kb`.)

### Verifying heap integrity

Use `Mem_Check("checkpoint_name")` for a full integrity check (aborts on corruption). Or `Mem_VerifyCanaries("label")` for a canary scan without aborting (returns count of corrupt canaries across managed-heap blocks and valid STATIC buffers).

### Working with the debug companion

The `ramcast_dbg_flags` flag (defined in `core.c`) controls which features are active at runtime. It is a bitmask of:
- `RAMCAST_DBG_CANARY` (0x01)
- `RAMCAST_DBG_FILL` (0x02)
- `RAMCAST_DBG_TRACK` (0x04)
- `RAMCAST_DBG_LOGGING` (0x08)

When the debug companion is linked, `ramcast_debug_lifecycle_init()` sets all four flags. There is no public per-flag setter; `Mem_SetDebugLevel()` only controls log verbosity (and `Mem_SetDebugOutput`/`Mem_SetDebugFile`/`Mem_SetDebugCallback` configure logging). Internal code may mask `ramcast_dbg_flags` directly.
