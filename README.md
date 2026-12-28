# ramcast

Memory manager for Sega Dreamcast homebrew (SH-4), also built for Linux so
you can test and debug the same code on your host.

It's meant to replace `malloc`/`free` in a game: a tagged managed heap plus
"islands" (fixed-size pools with O(1) bump allocation) that you can reset in
one call when a level or subsystem shuts down. On Dreamcast, zeroing and
non-cached copies go through the SH-4 store queues.

The pool is auto-sized, so it works on stock 16 MB consoles and 32 MB
RAM-modded Dreamcasts as well as the Linux simulation build.

Used in the Makroncast Quake II port. Written by Daniel Espinosa
(Shockblast).

## Features

- **Pools you reset instead of freeing**: islands are fixed-size memory
  pools with no per-block headers and O(1) bump allocation. When a level or
  subsystem is done, `Mem_ClearIsland` resets it in one call, or
  `Mem_EraseIsland` wipes it via store queues first. Mark/release covers
  temporary scopes, top-down allocations let workspace share an island
  without invalidating existing buffers, and `Mem_SetFallback` handles
  overflow.
- **A heap for everything else**: `Mem_Alloc`/`Mem_Free`/`Mem_Realloc`/
  `Mem_Calloc`, 32-byte aligned, with tags and `Mem_FreeTag`/`Mem_EraseTag`
  bulk teardown. `Mem_AllocTagged` allocates from the island owning the tag
  when there is one and falls back to the heap when it's full.
- **See where the RAM went**: `Mem_Stats`/`Mem_GetStats`/`Mem_DumpMap` report
  pool, island and heap usage, fragmentation and the largest free block.
  Named buffers (`Mem_BufferCreate` for islands,
  `Mem_BufferCreateDynamic` for resizable heap buffers) can be enumerated
  and dumped; optional named regions track used bytes in sub-ranges.
  Clearing an island invalidates static buffer handles via an epoch, so
  stale handles return NULL/0 until their slot is reused.
- **Memory helpers with Dreamcast paths**: `Mem_ZeroSQ`, `Mem_CopySQ`,
  `Mem_Set*` and `Mem_Copy` deal with unaligned heads/tails for you and fall
  back to plain C on PC. On Dreamcast, SQ operations use KOS `dc/sq.h` and
  SH4ZAM; cacheable copies use SH4ZAM's cached memcpy.
- **Debug build when you need it**: linking `libramcast_debug` adds canaries,
  `0xCD`/`0xFA` fill patterns, allocation tracking with `file:line`, leak
  reports, crash dump and a binary metadata snapshot (`Mem_DebugSnapshot`).
  The base library keeps weak no-op hooks, so there's no overhead until you
  link the debug library.
- **Route existing malloc calls**: `libramcast_wrap` provides
  `-Wl,--wrap=malloc,free,calloc,realloc,memalign` interceptors for
  middleware that calls libc directly, plus a fallback hook to divert
  specific sizes elsewhere. It's a separate library, so you opt in only
  when you want wrapping.
- **Same code on PC**: the Linux build implements the same API for host
  debugging, and `make test_asan_pc` runs the PC test suite under
  AddressSanitizer and UndefinedBehaviorSanitizer.

## Requirements

- Dreamcast builds: KallistiOS (KOS) 2.x and the SH-4 toolchain
  (`source environ.sh`).
- SH4ZAM (optional, Dreamcast builds): optimized `memcpy`/SQ copy routines
  by Falco Girgis and contributors, built via kos-ports and linked as
  `-lsh4zam`. Set `USE_SH4ZAM=no` to build without it (KOS SQ helpers and C
  fallbacks are used instead); otherwise programs linking `libramcast_dc.a`
  must also link `-lsh4zam`.
- PC builds: gcc and make. No KOS needed.

## Building

```bash
git clone https://github.com/Shockblast/ramcast
cd ramcast

./ramcast pc    # PC libraries + debug companion
./ramcast pc32    # PC libraries 32 bit + debug companion
./ramcast dc    # Dreamcast libraries + debug companion
```

`./ramcast` wraps make and picks where to build (host toolchain or the
configured podman container; use `COMPILE_HOST=1 ./ramcast dc` to force
the host). It builds into `lib/`:

- `lib/libramcast_pc.a` / `lib/libramcast_dc.a` — base library
- `lib/libramcast_debug_pc.a` / `lib/libramcast_debug_dc.a` — debug companion
- `lib/libramcast_wrap_pc.a` / `lib/libramcast_wrap_dc.a` — optional
  `--wrap` interceptors for third-party `malloc`/`free` calls

Use `make pc` / `make dc` directly if you only want the base library or
don't use the wrapper script. Public headers are in `include/ramcast/`.

## Linking

Base library only:

```makefile
# Dreamcast (also link -lsh4zam from the KOS sysroot)
KOS_LIBS += -lramcast_dc

# Linux
LDFLAGS += -lramcast_pc
```

Debug companion (link it first with `--whole-archive`):

```makefile
LDFLAGS += -Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc
```

## Example

```c
#include <ramcast/ramcast.h>

/* Application-defined allocation tags live at RC_TAG_USER_BASE and up. */
enum {
    TAG_LEVEL1 = RC_TAG_USER_BASE + 1,
    TAG_LEVEL2,
};

int main(void) {
    Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

    /* Mem_CreateIsland(name, size_bytes, tag, type) */
    ramcast_island_t level = Mem_CreateIsland(
        "Level1", RAMCAST_MB(2), TAG_LEVEL1, RAMCAST_ISL_STATIC);

    void *buf = Mem_IslandAlloc(level, RAMCAST_KB(64));
    Mem_ZeroSQ(buf, RAMCAST_KB(64));

    /* ... use level ... */

    Mem_ClearIsland(level); /* O(1) reset */
    return 0;
}
```

Named buffers:

```c
#include <ramcast/ramcast.h>

/* Tags are just application-defined IDs for grouping and bulk frees. */
enum {
    TAG_ASSETS = RC_TAG_USER_BASE + 1, /* island */
    TAG_TEXTURES,                      /* buffer data */
    TAG_SFX,                           /* buffer data */
    TAG_STREAMING,                     /* DYNAMIC buffer data */
};

int main(void) {
    Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

    /* Mem_CreateIsland(name, size_bytes, tag, type) */
    ramcast_island_t assets = Mem_CreateIsland(
        "Assets", RAMCAST_MB(2), TAG_ASSETS, RAMCAST_ISL_STATIC);

    /* Mem_BufferCreate(island, name, size_bytes, tag) */
    ramcast_buffer_t tex =
        Mem_BufferCreate(assets, "wall_tex", RAMCAST_KB(512), TAG_TEXTURES);
    ramcast_buffer_t snd =
        Mem_BufferCreate(assets, "jump_sfx", RAMCAST_KB(64), TAG_SFX);

    uint8_t pixel_data[1024];
    Mem_BufferLoad(tex, pixel_data, sizeof(pixel_data));

    for (ramcast_buffer_t cur = Mem_BufferFirst(assets); cur;
         cur = Mem_BufferNext(cur)) {
        printf("[%s] tag=%d size=%zu\n", Mem_BufferName(cur),
               Mem_BufferTag(cur), Mem_BufferSize(cur));
    }

    ramcast_buffer_t found = Mem_BufferFind(assets, "jump_sfx");
    if (found)
        Mem_BufferZero(found);

    Mem_IslandLock(assets); /* freeze island: no more allocs/buffer changes */

    /* Mem_BufferCreateDynamic(name, initial_size, max_size, tag) */
    ramcast_buffer_t dyn = Mem_BufferCreateDynamic(
        "stream", RAMCAST_KB(32), RAMCAST_MB(2), TAG_STREAMING);
    Mem_BufferResize(dyn, RAMCAST_KB(128));

    return 0;
}
```

## Debug companion

```c
#include <ramcast/ramcast.h>

Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

Mem_SetDebugLevel(RC_DBG_TRACE); /* or RC_DBG_WARN, etc. */

Mem_DebugCheck();       /* heap integrity + canaries */
Mem_DebugLeakReport();  /* unfreed allocations with caller info */
Mem_DebugCrashDump();   /* islands and heap state */
Mem_DebugSnapshot("/tmp/ramcast_crash.rcdump"); /* binary metadata snapshot, no memory contents */

Mem_SetDebugOutput(RC_DBG_OUT_BOTH);   /* serial + file */
Mem_SetDebugFile("/pc/logs/ramcast.log");
```

## Tests

```bash
./ramcast test-pc          # PC tests (64-bit)
./ramcast debug-test-pc    # debug companion tests
make test_asan_pc          # PC tests under ASan/UBSan
```

## On-device testing (Dreamcast + SD/Dreamshell)

Serial output isn't available on real hardware, so the DC tests and demo
mirror their output to the screen (`tests/dreamcast/screen.h`: 640x480
framebuffer with a small font, avoiding dbgio/FS contention with Dreamshell):

```bash
./ramcast all    # builds lib, bin/dreamcast/*.elf + *.bin, and demo
```

Copy `bin/dreamcast/*.bin` to the SD card and launch them from Dreamshell's
file manager (`make test-bin` rebuilds just the binaries). Each test shows
live progress, ends with a green `PASS` or red `FAIL` banner, waits for
START on the controller, then keeps the report on screen until reset.
Suggested order: `test_ramcast` → `test_kos_coexistence` → SQ benches → the
rest.

> **Use the `.bin` files with Dreamshell, not `.elf`.** Build them with
> `make test-bin` (requires KOS). Dreamshell's file manager runs `.elf`
> *in-process* inside itself (`exec -e` calls your `main` as a function:
> stdout can block, video re-init can hang, and the RAM audit starves
> resident threads). A `.bin` (`exec -b` → `arch_exec`) takes over the
> machine cleanly, like an emulator boot.

## Configuration

Copy `config.mk.example` to `config.mk`, or pass flags to make:

| Flag | Default | Description |
|------|---------|-------------|
| `BUILD` | `release` | `release` (`-O2 -DNDEBUG`) or `debug` (`-O0 -g`) |
| `USE_SH4ZAM` | `yes` | SH4ZAM memcpy on Dreamcast |
| `WITH_MEM_LOGGING` | `no` | Compile `RAMCAST_LOG()` diagnostics into the base library (OOM/fallback/guard warnings; debug companion always enables logging) |
| `RAMCAST_INTERNAL_KB` | `8` | Internal island size in KB. The debug tracker needs 512+; `./ramcast pc` and the debug-test targets default to 512 and force a rebuild. |

## Credits

Created by Daniel Espinosa (Shockblast) with AI-assisted development using
DeepSeek and Muse Spark.

## License

MIT. See `LICENSE`.
