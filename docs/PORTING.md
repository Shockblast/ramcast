# Porting ramcast to a New Platform

ramcast isolates architecture-specific code behind a platform layer. To
add a platform `<name>` (lowercase, e.g. `ps2`; macro uppercase,
e.g. `PLATFORM_PS2`) implement the pieces below and wire them into the
build.

Reference implementations:
`src/platform/dreamcast/` and `src/platform/linux/`.

## 1. Platform Selection

Add `-DPLATFORM_<NAME>` to the platform's CFLAGS and add `<name>` to every
conditional that currently lists `PLATFORM_DREAMCAST` / `PLATFORM_LINUX`:

- `include/ramcast/ramcast.h` (platform-specific extra headers, e.g. the
  Dreamcast `sh4.h` for `ram_pref`)
- `include/ramcast/internal/cache.h`
- `include/ramcast/internal/io.h`
- `include/ramcast/internal/lock.h`
- `include/ramcast/internal/time.h`
- `include/ramcast/internal/file.h`
- `src/platform/platform.h`
- `src/platform/dispatch.c`

Each of those internal headers ends in `#error "RAMCAST: Unknown platform"`;
add an `#elif defined(PLATFORM_<NAME>)` branch including
`../<name>/internal/<header>.h`.

Also check platform-conditional sections in `src/core.c` (lock storage and
`platform_mutex_init()` call), `src/stats.c` (`Mem_GetTotalRAM`,
Dreamcast-only report lines) and `src/island.c`/`src/managed.c` if needed.

## 2. Required Headers

Create `include/ramcast/<name>/internal/` with:

### `cache.h`

Included after `RAMCAST_INLINE` and the attribute macros are defined, so it
may use them. Required definitions:

```c
#define RAMCAST_CACHE_LINE 32
#define RAMCAST_RAM_BASE   0            /* physical RAM base used by stats/map */
#define RAMCAST_ALIGN_32(x) (((x) + 31) & ~31)
#define RAMCAST_ISLAND_GUARD_SIZE 32
#define RAMCAST_DEFAULT_STACK_MARGIN (32 * 1024)   /* 1 MB on Dreamcast */

static RAMCAST_INLINE void ram_pref(const void *addr) { /* prefetch hint */ }
```

`ram_pref` may instead live in a platform header included from
`ramcast.h` (as Dreamcast does with `dreamcast/internal/sh4.h`), but it
must be visible wherever `RAMCAST_PREFETCH_*` is used. If SH4ZAM is used,
`internal/cache.h` already includes `<sh4zam/shz_mem.h>` under
`WITH_SH4ZAM && __DREAMCAST__`.

### `io.h`

```c
#define RAMCAST_PRINTF(...) /* platform printf, e.g. printf/dbgio_printf */

static RAMCAST_INLINE void ram_cache_inval(void *start, size_t size);
static RAMCAST_INLINE void ram_cache_wback_inval(void *start, size_t size);
static RAMCAST_INLINE void ram_cache_wback(void *start, size_t size);
```

`RAMCAST_PRINTF` backs `RAMCAST_LOG` when `WITH_MEM_LOGGING=1` and debug
output. The cache helpers may be no-ops on platforms without a data cache.

### `lock.h`

```c
#define RAMCAST_LOCK()   /* acquire recursive allocator lock */
#define RAMCAST_UNLOCK() /* release */
```

The lock must be recursive/reentrant: debug hooks and internal helpers can
call other public API that locks again, and some functions call nested
sections. Provide whatever backing storage/init the macros need:

- Linux: recursive `pthread_mutex_t` (`linux_mutex_init` via
  `platform_mutex_init()`, `pthread_once`).
- Dreamcast: IRQ-disable with a global depth counter and saved SR
  (`ram_irq_depth`, `ram_irq_saved_sr`); `RAMCAST_LOCK` must disable IRQs
  before publishing the depth.

Note: `src/core.c` currently defines the lock storage with
`#ifdef PLATFORM_LINUX` (pthread mutex) and `#else` (Dreamcast IRQ depth),
and calls `platform_mutex_init()` only under `#ifdef PLATFORM_LINUX`.
Update those conditionals (and `dispatch.c`/`platform.h` if adding an init
hook) for your lock implementation. On Dreamcast, never call `Mem_*` from
ISRs.

### `time.h`

```c
#define RAMCAST_GETTIME() /* uint64_t nanoseconds, monotonic if possible */
```

### `file.h`

```c
#define RAMCAST_FILE_OPEN(path, mode)    /* return opaque void * handle */
#define RAMCAST_FILE_READ(buf, size, fp) /* read up to size bytes */
#define RAMCAST_FILE_CLOSE(fp)
#define RAMCAST_FILE_VALID(fp)           /* nonzero if valid */
#define RAMCAST_FILE_TOTAL(fp)           /* file size as size_t */
```

The Dreamcast version uses KOS `fs_open`/`fs_read`/`fs_close`; Linux uses
`stdio` (`fopen`/`fread`/`fclose`, `ftell`/`fseek` for size).

## 3. Platform Source Files

Create `src/platform/<name>/` with headers + implementations using the
`<name>_*` prefix.

### Memory reservation — `mem.h` / `mem.c`

```c
void <name>_mem_reserve(uintptr_t *start, size_t *size, size_t requested);
```

Reserves a contiguous pool, aligned to `RAMCAST_CACHE_LINE` (32 bytes).
- `requested == 0`: auto-size (Dreamcast reserves all contiguous RAM up to
  the stack margin via `sbrk`; Linux reserves 32 MB via `posix_memalign`).
- `requested != 0`: requested size/ceiling — reserve `min(available,
  requested)`.
- On failure set `*start = 0; *size = 0;`.
- Size must be at least 64 KB and a multiple of the cache line after
  alignment.
- `ramcast_audit()` calls this from `Mem_Init` through
  `platform_mem_reserve()`. Do not reserve the Internal Island separately:
  ramcast carves it from the top of the reserved pool.

### Store Queue / bulk helpers — `sq.h` / `sq.c`

```c
void <name>_mem_zero_sq(void *dest, size_t size);
void <name>_mem_copy_sq(void *dest, const void *src, size_t size);
void <name>_mem_set32_sq(void *dest, uint32_t val, size_t count);
```

`<name>_mem_set32_sq` receives a 4-byte-aligned destination and a count
already rounded down to a multiple of 8 `uint32_t` values (32-byte chunks);
the implementation aligns the start to a 32-byte boundary and handles scalar
head/tail itself (see `dc_mem_set32_sq`). The zero/copy helpers are called
with ranges already validated by the public wrappers; use scalar fallbacks
when the platform has no Store Queue. Linux stubs simply use
`memset`/`memcpy`/a word loop.

### Map report — `stats.h` / `stats.c`

```c
void <name>_dump_map(void);
```

Prints the physical memory map used by `Mem_DumpMap()` (Dreamcast prints a
grid; Linux logs that the map is disabled).

## 4. Dispatch Layer

`src/platform/platform.h` includes the platform headers under the active
`PLATFORM_<NAME>` and declares the generic entry points:

```c
void platform_mem_reserve(uintptr_t *start, size_t *size, size_t requested);
void platform_dump_map(void);
void platform_mutex_init(void);

void platform_mem_zero_sq(void *dest, size_t size);
void platform_mem_copy_sq(void *dest, const void *src, size_t size);
void platform_mem_set32_sq(void *dest, uint32_t val, size_t count);
```

`src/platform/dispatch.c` routes each `platform_*` function with
`#if defined(PLATFORM_<NAME>)` to `<name>_*`. Add your branch there
(including `platform_mutex_init` if your lock needs initialization).

## 5. Build System

In the `Makefile`:

1. Add the platform objects variable:

   ```makefile
   LIB_C_OBJS_PLATFORM_<NAME> := src/platform/<name>/mem.o \
                                  src/platform/<name>/sq.o \
                                  src/platform/<name>/stats.o
   ```

   Add any extra files (e.g. `mutex.o`) to it as well.
2. Add platform flags (`-DPLATFORM_<NAME>`, plus platform includes/libs) and
   wire `$(LIB_C_OBJS_PLATFORM_<NAME>)` into the relevant `OBJS_*` list
   (`OBJS_PC`, `OBJS_PC32`, `OBJS_HW`, or a new target as appropriate).
3. Ensure the compile rule builds into `build/<target>/...` with
   `-I$(INC_DIR)` (`INC_DIR := include`) so `<ramcast/...>` and
   `internal/...` headers resolve.
4. Run the PC/unit tests on the new target where possible; tests use
   `assert()` and rely on `Mem_*` initialization/auto-init.

## Reference Platforms

- **Dreamcast (SH-4)**: `sbrk` reservation up to a 1 MB stack margin,
  IRQ-based recursive lock, KOS Store Queue + SH4ZAM memory paths,
  `Mem_DumpMap` physical grid.
- **Linux**: `posix_memalign` pool (32 MB default), recursive pthread mutex,
  scalar `memset`/`memcpy` fallbacks, `stdio` file helpers, `Mem_DumpMap`
  disabled message.
