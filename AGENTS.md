# AGENTS.md — AI Guide for ramcast

## Overview

**ramcast** is a high-performance memory manager for **Sega Dreamcast** (SH-4 CPU). MIT license. Author: Daniel Espinosa (Shockblast). Used in the Quake 2 port (Makroncast).

- **Language:** C99/C11 with GNU extensions (`__attribute__`, `__builtin_expect`)
- **Store Queues / cache:** Dreamcast SQ goes through KOS `<dc/sq.h>` (`sq_lock`/`sq_wait`/`sq_clr`/`sq_cpy`/`sq_set32`) and SH4ZAM `shz_sq_memcpy32`/`shz_memcpy32` + KOS cache helpers; no direct QACR/SQ0 poking.
- **Build:** GNU Make + `./ramcast` script (podman wrapper for the KOS toolchain)
- **Testing:** self-contained C programs with `assert()` (no external framework)
- **Dual-target:** Dreamcast (real hardware/emulator) + Linux (GDB/Valgrind)

**Main purpose:** Replace `malloc`/`free` with hardware-accelerated operations using the SH-4 **Store Queue (SQ)** (32-byte bursts, write-combine, ~800 MB/s). Islands are pre-carved memory pools with O(1) bump allocation.

## Build

**Recommended entry point:** `./ramcast pc` (for 64-bit Linux with debug companion).

**Main targets:**

| Command | Description |
|---|---|
| `make pc` | Base library Linux 64-bit → `lib/libramcast_pc.a` |
| `make debug_pc` | Base + debug companion → `lib/libramcast_pc.a` + `lib/libramcast_debug_pc.a` |
| `make test_pc` | Build and run tests on PC |
| `make test_debug_pc` | Build and run debug companion tests |
| `make demo_pc` | Build and run demo |
| `make dc` / `make debug_dc` | Dreamcast (requires KOS) → `lib/libramcast_dc.a` + debug |
| `make config` | Show current configuration |
| `make check` | Verify toolchain |
| `make clean` | Remove `build/`, `bin/`, `lib/` |

**`config.mk` flags** (copy from `config.mk.example`):

| Flag | Default | Description |
|---|---|---|
| `BUILD` | `release` | `release` (`-O2 -DNDEBUG`) or `debug` (`-O0 -g`) |
| `USE_SH4ZAM` | `yes` | SH4ZAM memcpy on Dreamcast |
| `USE_SQ` | `yes` | Store Queue writes (Dreamcast) |
| `WITH_MEM_LOGGING` | `no` | Enable `RAMCAST_LOG()` in the base library |
| `RAMCAST_INTERNAL_KB` | `8` | Internal universe size in KB (use 512+ for debug-companion sessions) |

**PC:** builds with `gcc` (native). **PC 32-bit:** `make pc32`, `make debug_pc32` (-m32). **Dreamcast:** `sh-elf-gcc` via KOS.

The debug companion **always** builds with `WITH_MEM_LOGGING=1` (forced in the Makefile debug rules).

**KOS sysroot (modern KOS ≥ 2.2.3):** `make install_dreamcast` installs into `$(KOS_SYSROOT)/lib` + `$(KOS_SYSROOT)/include/ramcast` (falling back to the addons tree when `KOS_SYSROOT` is unset). SH4ZAM is **linked** (`-lsh4zam` from the sysroot, kos-ports build), not embedded. Consumers of `libramcast_dc.a` must also link `-lsh4zam` (Makroncast already does).

## Code structure

```
include/ramcast/
  ramcast.h              → master public header (includes everything)
  memory.h               → public API: Mem_Alloc, Mem_Free, Mem_CreateIsland, etc.
  ramcast_debug.h        → debug companion API
  internal/              → internal headers (types, cache, canary, lock, io, etc.)
    buffer.h             → struct ramcast_buffer_s, buffer types
  dreamcast/internal/    → Dreamcast-specific headers (SH-4, 32B cache, IRQ lock)
  linux/internal/        → Linux-specific headers (pthread lock, emulated cache)
src/
  core.c                 → global state + Mem_Init + Internal Island (configurable, default 8 KB)
  island.c               → island create/alloc/clear/erase/destroy + lock/unlock
  buffer.c               → named buffer API (STATIC/DYNAMIC)
  region.c               → named region API (hierarchical breakdown)
  managed.c              → managed heap: alloc/free/realloc/tags (doubly-linked free-list, first-fit)
 wrap/ramcast_wrap.c    → optional linker --wrap interceptors (libramcast_wrap_*; tag + fallback hook)
  stats.c                → Mem_Stats, Mem_DumpMap, Mem_Check (full integrity)
  debug_stubs.c          → weak no-op stubs for all debug hooks
  debug/                 → strong debug companion implementations
    debug.c              → lifecycle hooks
    log.c                → logging system (levels, multiple outputs)
    canary.c             → canary write/verify/report
    track.c              → alloc/free tracking (8192-bucket hash table)
    crash.c              → post-mortem crash dump
    guard.c              → island guard verification
    snapshot.c           → Mem_DebugSnapshot: binary metadata snapshot (stdio)
  platform/
    dispatch.c           → platform_mem_* routing → dc_* or linux_* (#ifdef PLATFORM_*)
    dreamcast/           → sbrk, IRQ lock, SQ via KOS dc/sq.h + sh4zam
    linux/               → posix_memalign, pthread mutex, memset/memcpy fallbacks
tests/                   → multiplatform tests
tests/dreamcast/         → Dreamcast-only tests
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

**User include:** only `#include <ramcast.h>`. Internal headers must not be used directly.

**Backward compat:** there are legacy aliases (`mem_island_t` → `ramcast_island_t`, `ISL_STATIC` → `RAMCAST_ISL_STATIC`, etc.). In new code, use the `ramcast_*` and `RC_*` names.

**Auto-init:** `Mem_Alloc` and `Mem_CreateIsland` call `Mem_Init` automatically if not initialized.

## Architectural patterns

### 1. Weak/Strong Override (Debug Companion)
- **Base library** (`src/debug_stubs.c`): defines all debug hooks as `__attribute__((weak))` no-ops
- **Debug companion** (`src/debug/*.c`): defines strong implementations that override the stubs at link time
- **Result:** zero overhead when the debug lib is not linked. Overhead only for those who link `-lramcast_debug`

### 2. Platform Dispatch
- `src/platform/dispatch.c` uses `#ifdef PLATFORM_DREAMCAST` / `PLATFORM_LINUX` to route to the right implementation
- Each platform has its own directory with implementations

### 3. Head/Body/Tail (SQ Operations)
- SQ operations require 32-byte alignment
- Unaligned leading part (head) → standard ops
- Aligned body (body) → SQ bursts
- Unaligned trailing part (tail) → standard ops

### 4. Magic/Sentinel (Corruption Detection)
- Every managed block has `RAMCAST_BLOCK_MAGIC` (0x4D454D42) and `RAMCAST_BLOCK_SENTINEL` (0xDEADBEEF)
- `Mem_Check()` verifies magic, sentinel, canary and linkage

### 5. Doubly-linked Free-list + First-fit
- Managed heap uses a doubly-linked list
- First-fit for allocation
- Coalescing of adjacent free blocks on free

### 6. Recursive Lock
- Internal debug functions may call public API that also locks
- Solution: recursive mutex on Linux (pthread), IRQ-depth counter on Dreamcast

## Global State

Defined in `src/core.c`, declared in `include/ramcast/internal/types.h`:

```c
extern uint8_t *ramcast_pool;                 // raw memory pool
extern size_t ramcast_pool_total;             // total pool size
extern uint8_t *ramcast_current_floor;        // bump pointer for island carving
extern struct ramcast_island_s *ramcast_island_head;  // island linked list
extern struct ramcast_island_s *ramcast_island_tail;
extern ramcast_block_t *ramcast_fast_head;    // managed heap free-list head
extern uint8_t *ramcast_managed_heap_end;     // end of the System island
extern size_t ramcast_stack_margin;           // margin between pool and stack
extern int ramcast_dbg_flags;                 // bitmask of active debug features
```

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
| **Canary** | `src/debug/canary.c` | `RAMCAST_DBG_CANARY` (0x01) | Writes `0xDEADCAFE` at the end of each alloc; verifies on free + `Mem_DebugCheck` |
| **Fill patterns** | `src/debug/debug.c` | `RAMCAST_DBG_FILL` (0x02) | `0xCD` on alloc (detects uninitialized reads), `0xFA` on free (detects use-after-free) |
| **Tracker** | `src/debug/track.c` | `RAMCAST_DBG_TRACK` (0x04) | 8192-bucket hash table, records alloc/free with `__FILE__:__LINE__` for leak detection |
| **Guard** | `src/debug/guard.c` | (always active if linked) | Verifies guards around island data |
| **Crash dump** | `src/debug/crash.c` | (always active if linked) | Full post-mortem heap snapshot |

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
| `ramcast_debug_guard_set(addr, count)` | Write guard at `addr` |
| `ramcast_debug_guard_verify(addr, count, island, side)` | Verify guard; returns 1=OK, 0=corrupt |
| `ramcast_debug_track_alloc(ptr, size, tag, file, line)` | Record alloc |
| `ramcast_debug_track_free(ptr)` | Record free |
| `ramcast_debug_track_resize(ptr, size)` | Update tracked block size after in-place realloc |
| `ramcast_debug_leak_dump()` | Dump leaks |
| `ramcast_debug_fill_init(ptr, size)` | Fill 0xCD |
| `ramcast_debug_fill_dead(ptr, size)` | Fill 0xFA |
| `ramcast_debug_lifecycle_init()` | Initialize debug companion |
| `ramcast_debug_lifecycle_shutdown()` | Shut down debug companion |
| `ramcast_debug_crash_dump(trigger)` | Post-mortem crash dump |

### Lifecycle

1. `Mem_Init` → `ramcast_debug_lifecycle_init()` → initializes tracker, log, etc.
2. Each `Mem_Alloc`/`Mem_AllocTagged` → `ramcast_debug_track_alloc()` + `ramcast_debug_fill_init()` + `ramcast_debug_canary_set()`
3. Each `Mem_Free` → `ramcast_debug_canary_verify()` + `ramcast_debug_fill_dead()` + `ramcast_debug_track_free()`
4. At program end → `ramcast_debug_lifecycle_shutdown()` → leak dump. On Linux this is registered via `atexit()` at init; on Dreamcast call it explicitly before exit if you want the dump.

## Testing

**No external framework.** Each test is a self-contained C program with `main()` using `assert()`.

**Multiplatform tests** (build on PC and Dreamcast):
`test_ramcast.c`, `test_alignment.c`, `test_islands.c`, `test_stress.c`, `test_bench.c`, `test_erase.c`, `test_external_pressure.c`, `test_stack_config.c`, `test_sq_unaligned.c`, `test_buffers.c`

**Dreamcast-only tests** (require KOS):
`tests/dreamcast/test_sq_bench.c`, `tests/dreamcast/test_sq_stress.c`, `tests/dreamcast/test_kos_coexistence.c`

**Debug companion test:** `test_debug.c` → `make test_debug_pc`

**Test verdicts:**
- Exit code 0 = pass
- Exit code 0 = pass (PC tests return from `main` on Linux; on DC they hold the verdict on screen)
- On PC builds a timeout (124) is a **FAIL** (a hang is a hang) — the Makefile enforces this
- Any other exit code = fail

**Run tests:** `make test_pc` (64-bit PC), `make test_debug_pc` (debug companion)

### 7. Buffer API (Named Buffers)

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

void Mem_BufferLoad(ramcast_buffer_t buf, const void *data, size_t size);
void Mem_BufferZero(ramcast_buffer_t buf);
void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val);
int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size);  /* DYNAMIC or last STATIC only */
void Mem_BufferDestroy(ramcast_buffer_t buf);

/* Navigation */
ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island);
ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf);
ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name);
int Mem_BufferCount(ramcast_island_t island);

/* Runtime island control */
void Mem_IslandLock(ramcast_island_t island);
void Mem_IslandUnlock(ramcast_island_t island);
```

**Structure:**
- `ramcast_buffer_s`: inline ~96B header (name, data, size, capacity, max_size, tag, next, epoch, type, island, magic), 32B-aligned
- STATIC: header + data inline in the island (bump). POP-LAST: destroying the last buffer reclaims space
- DYNAMIC: header in the Internal Island, data in the managed heap via `Mem_AllocTagged`
- Epoch: each island has a counter. On Clear/Erase, epoch++ and inherited buffers are invalidated without touching memory

**New island flags:**
- `buffer_mode` (0/1): set when the first buffer is created. If 1, the island holds buffers
- `locked` (0/1): `Mem_IslandLock` blocks Create/Destroy on that island
- `epoch` (uint32_t): counter for invalidation on Clear/Erase

### 8. Internal Island

Carved from the top of the audited pool on every `Mem_Init`. Size is configurable
via `RAMCAST_INTERNAL_KB` (default 8, 512+ for debug companion sessions).
Used by:
- Debug companion: tracker hash table, tracker nodes, debug state
- DYNAMIC buffer headers: via `ramcast_internal_alloc(size, align)`

## Guides for common tasks

### Adding a new public function

1. Declare it in `include/ramcast/memory.h` with the `Mem_*` prefix
2. If it needs attributes: `RAMCAST_ATTR_MALLOC`, `RAMCAST_ATTR_HOT`, etc.
3. Implement it in the matching `.c` (`managed.c`, `island.c`, `stats.c`, etc.)
4. If it has a tagged variant, name it `Mem_*Tagged()`
5. Document it in `docs/API.md`
6. Add an `RC_*` alias if relevant in `include/ramcast/internal/types.h`
7. Keep legacy backward-compat aliases if legacy naming exists

### Adding a new debug function

1. Add a weak stub in `src/debug_stubs.c` with `__attribute__((weak))`
2. Add the declaration in `include/ramcast/ramcast_debug.h`
3. Implement the strong version in `src/debug/` (create a new `.c` if needed)
4. If it is a new `.c`, add it to `DEBUG_OBJS` in the `Makefile` (line ~161)
5. Call the hook from the relevant point in the base library

### Adding a new test

1. Create `tests/test_name.c` with `main()` and use `assert()` for checks
2. Print PASS/FAIL at the end
3. On PC: `#ifdef PLATFORM_LINUX` → `return 0;` at the end, `#else` → `while(1);` for DC
4. If multiplatform: add to `TEST_SRCS` in Makefile:56
5. If Dreamcast-only: add to `DC_TEST_SRCS` in Makefile:67
6. Run with `make test_pc`

### Porting to a new platform

See `docs/PORTING.md`. In short:
1. Create `include/ramcast/<platform>/internal/` (cache.h, lock.h, io.h, time.h)
2. Create `src/platform/<platform>/` (mem.c, sq.c, mutex.c, stats.c)
3. Add `PLATFORM_<NAME>` in `dispatch.c`
4. Add `OBJS_PLATFORM_<NAME>` in the Makefile

### Switching between release/debug builds

```bash
make pc BUILD=debug        # PC with -O0 -g
make test_pc BUILD=debug   # tests with debug symbols
```

### Verifying heap integrity

Use `Mem_Check("checkpoint_name")` for a full integrity check (aborts on corruption). Or `Mem_VerifyCanaries("label")` for a canary scan without aborting (returns count of corrupt canaries).

### Working with the debug companion

The `ramcast_dbg_flags` flag (defined in `core.c`) controls which features are active at runtime. It is a bitmask of:
- `RAMCAST_DBG_CANARY` (0x01)
- `RAMCAST_DBG_FILL` (0x02)
- `RAMCAST_DBG_TRACK` (0x04)
- `RAMCAST_DBG_LOGGING` (0x08)

When the debug companion is linked, all flags are active by default. They can be tuned with `Mem_SetDebugLevel()` and other setters.
