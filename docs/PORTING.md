# Porting ramcast to a New Platform

ramcast uses a platform dispatch layer to isolate architecture-specific code.
To add a new platform, implement the following components.

## 1. Platform Detection

Add a `-DPLATFORM_<NAME>` flag to the build system (e.g. `-DPLATFORM_PS2`).
Update `src/platform/platform.h` and platform `#include` guards.

## 2. Required Components

### Memory Reservation (`src/platform/<name>/mem.h` + `mem.c`)

```c
void <name>_mem_reserve(uintptr_t *start, size_t *size, size_t requested);
```

Reserves a contiguous aligned memory block. On Dreamcast this uses `sbrk` to
carve out RAM. On Linux it calls `posix_memalign`.

### Cache / Alignment (`include/ramcast/<name>/internal/cache.h`)

```c
#define RAMCAST_CACHE_LINE 32
#define RAMCAST_ALIGN_32(x) (((x) + 31) & ~31)
```

Define `RAMCAST_CACHE_LINE`, `RAMCAST_ALIGN_32`, `ram_pref()`, and other
cache-control primitives.

### IO / Print (`include/ramcast/<name>/internal/io.h`)

```c
#define RAMCAST_PRINTF(...) /* platform printf equivalent */
void ram_cache_inval(void *start, size_t size);
void ram_cache_wback_inval(void *start, size_t size);
void ram_cache_wback(void *start, size_t size);
```

`RAMCAST_PRINTF` is used by `RAMCAST_LOG`. Cache invalidation primitives are
needed for Store Queue operations.

### Locks (`include/ramcast/<name>/internal/lock.h`)

```c
#define RAMCAST_LOCK()    /* acquire mutex / disable IRQs */
#define RAMCAST_UNLOCK()  /* release */
```

On Dreamcast this saves/restores SR (IRQ disable). On Linux it uses `pthread_mutex`.

### Stats (`src/platform/<name>/stats.h` + `stats.c`)

```c
void <name>_dump_map(void);
```

Dumps platform memory layout (for `Mem_DumpMap`).

## 3. Optional: Store Queue Operations

If the platform has write-combining or store queue hardware:

### `src/platform/<name>/sq.h` + `sq.c`

```c
void <name>_mem_zero_sq(void *dest, size_t size);
void <name>_mem_copy_sq(void *dest, const void *src, size_t size);
void <name>_mem_set32_sq(void *dest, uint32_t val, size_t count);
```

The dispatch layer in `src/platform/dispatch.c` calls these when the
platform is active. Stub implementations (falling back to memset/memcpy)
are acceptable for platforms without SQ hardware.

## 4. Build System

Add object files to the Makefile:

```makefile
LIB_C_OBJS_PLATFORM_<NAME> := src/platform/<name>/mem.o \
                               src/platform/<name>/stats.o \
                               src/platform/<name>/sq.o
```

## Reference Platforms

- **Dreamcast (SH-4)**: Full SQ support, `sbrk`-based reservation, IRQ locks.
- **Linux**: `posix_memalign`, `pthread_mutex`, memcpy fallbacks for SQ.
