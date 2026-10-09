# ramcast
**High-Performance Memory Manager for Sega Dreamcast (SH-4)**

`ramcast` is a specialized memory allocator built to squeeze every drop of performance out of the Dreamcast's 16MB/32MB of main RAM. It replaces slow `malloc` calls with blazing-fast **Store Queue (SQ)** burst writes and provides a robust **Island System** for managing game subsystems.

---

## 🚀 Features

- **Store Queue Power**: `Mem_ZeroSQ` and `Mem_CopySQ` utilize the SH-4's 32-byte Write Combine Buffer to maximize bus throughput (**~800 MB/s**).
- **Island Architecture**: Carve out dedicated memory pools (Islands) for levels, renderers, or audio buffers. Resetting an island is O(1).
- **Named Buffers (NEW)**: Create taggable, named buffers within islands (`Mem_BufferCreate`) or on the managed heap (`Mem_BufferCreateDynamic`). Walk, find, resize, and dump them. Island lock/unlock prevents accidental modification in runtime.
- **Tag System**: Group allocations by `RC_TAG_LEVEL`, `RC_TAG_ENEMY`, etc., and free them all instantly with `Mem_FreeTag()`.
- **Entity Container**: A high-performance, handle-based entity manager with O(1) removals (Swap-and-Pop) and automatic defragmentation.
- **Multi-Target Support**:
	- `libramcast_dc.a` (DC): Store Queue burst writes for Dreamcast hardware and emulators.
	- `libramcast_pc.a` (PC): Native Linux build with the same Island API. Perfect for GDB/Valgrind debugging.
- **Safety First**: Canary guards (`0xDEADBEEF`, `0xDEADCAFE`) detect buffer overflows instantly.
- **Debug Companion Library** (`libramcast_debug`): link-time activated layer with allocation tracking, leak detection, fill patterns (0xCD/0xFA), log levels, and crash/post-mortem dump. Zero overhead when not linked — all hooks resolve to weak no-ops in the base library.

![Store Queue Benchmark](docs/sq_bench.png)


*Benchmark running on Flycast - 187 MB/s throughput!*

---

## 📋 Requirements
- **KallistiOS (KOS) 2.x**: Installed and configured (`source environ.sh`).
- **SH-4 Toolchain**: GCC (standard KOS setup).

## 🛠️ Usage

### 1. Build

```bash
git clone https://github.com/Shockblast/ramcast
cd ramcast

# PC (64-bit) — builds base + debug companion
./ramcast pc

# Dreamcast — builds base + debug companion
./ramcast dc

# Base-only (no debug lib): use make directly
make pc
```

This generates:
- `lib/libramcast_pc.a` / `libramcast_dc.a` — base allocator
- `lib/libramcast_debug_pc.a` / `libramcast_debug_dc.a` — debug companion

Headers are at `include/ramcast/`.

### 2. Linking

**Production (base only, zero overhead):**
```makefile
# Dreamcast
KOS_LIBS += -lramcast_dc

# Linux
LDFLAGS += -lramcast_pc
```

**Debug (with canaries, leak tracking, crash dump):**
```makefile
# Link debug lib FIRST with --whole-archive
LDFLAGS += -Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc
```

### 3. Code Example

```c
#include <ramcast.h>

int main() {
    // 1. Initialize with managed heap
    Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

    // 2. Create an Island for Level Data
    ramcast_island_t level = Mem_CreateIsland("Level1", RAMCAST_MB(2), RC_TAG_USER_BASE + 1, ISL_STATIC);

    // 3. Allocate from the Island (lightning fast!)
    void *buf = Mem_IslandAlloc(level, RAMCAST_KB(64));

    // 4. Hardware-accelerated zeroing
    Mem_ZeroSQ(buf, RAMCAST_KB(64));

    // 5. When the level ends, reset the island instantly (O(1))
    Mem_ClearIsland(level);

    return 0;
}
```

**Named Buffers:**

```c
#include <ramcast.h>

int main() {
    Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

    ramcast_island_t assets = Mem_CreateIsland("Assets", RAMCAST_MB(2), 100, ISL_STATIC);

    // Create named, taggable buffers in the island
    ramcast_buffer_t tex = Mem_BufferCreate(assets, "wall_tex", RAMCAST_KB(512), 1001);
    ramcast_buffer_t snd = Mem_BufferCreate(assets, "jump_sfx", RAMCAST_KB(64), 1003);

    // Load data into a buffer
    uint8_t pixel_data[1024];
    Mem_BufferLoad(tex, pixel_data, sizeof(pixel_data));

    // Walk all buffers
    ramcast_buffer_t cur = Mem_BufferFirst(assets);
    while (cur) {
        printf("[%s] tag=%d size=%zu\n", Mem_BufferName(cur),
               Mem_BufferTag(cur), Mem_BufferSize(cur));
        cur = Mem_BufferNext(cur);
    }

    // Find a specific buffer
    ramcast_buffer_t found = Mem_BufferFind(assets, "jump_sfx");
    if (found) Mem_BufferZero(found);

    // Lock island to prevent accidental creation/destruction at runtime
    Mem_IslandLock(assets);

    // DYNAMIC buffer on managed heap (resizable)
    ramcast_buffer_t dyn = Mem_BufferCreateDynamic("stream", RAMCAST_KB(32), RAMCAST_MB(2), 900);
    Mem_BufferResize(dyn, RAMCAST_KB(128));

    return 0;
}
```

### 4. Debug Companion

When linked with `libramcast_debug`, you get runtime-configurable debugging:

```c
#include <ramcast.h>

Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

// Control verbosity at runtime
Mem_SetDebugLevel(RC_DBG_TRACE);   // show everything
Mem_SetDebugLevel(RC_DBG_WARN);    // only warnings and errors

// Manual checks
Mem_DebugCheck();      // full heap integrity scan + canaries
Mem_DebugLeakReport(); // list unfreed allocations with caller info
Mem_DebugCrashDump();  // snapshot of all islands and heap state
Mem_DebugSnapshot("/tmp/ramcast_crash.rcdump"); // binary core dump for offline inspection

// Redirect output
Mem_SetDebugOutput(RC_DBG_OUT_BOTH);       // serial + file
Mem_SetDebugFile("/pc/logs/ramcast.log");
```

### 5. Remote Monitoring (RAMView) — *NEW*

The debug companion can serve **live memory metrics, events and control** to an
external tool over a Unix/TCP socket (PC/Linux host), without touching the
instrumented application's code — it only needs to link `libramcast_debug`.

Instrument the app:

```c
#include <ramcast.h>

Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });
Mem_DebugServerStartUnix("/tmp/ramcast_test.sock");   // or ...StartTcp(port)
```

Then observe it from the host (build with `make ramview_cli` / `ramview_gui`):

```bash
# Console view + integrity check
scripts/run_ramview_demo.sh cli --check

# Hierarchical memory tree (islands -> buffers -> named regions -> unnamed rest)
scripts/run_ramview_demo.sh cli --tree

# Desktop GUI (Dear ImGui + SDL2, requires libsdl2-dev)
scripts/run_ramview_demo.sh gui
```

The protocol (versioned, platform-agnostic) lives in
`include/ramcast/internal/ipc_proto.h`; the host client is
`tools/ramview/ramview_client.h`. The server streams metrics/tree only
when the GUI polls (no background push); per-alloc events are disabled
because no host consumes them.

### 6. On-device testing (Dreamcast + SD/Dreamshell)

Serial is unavailable on real hardware, so every DC test and the demo
mirror their output to the screen (`tests/dreamcast/screen.h`: 640x480
framebuffer + minifont, no dbgio/FS contention with Dreamshell):

```bash
./ramcast all            # builds lib + bin/dreamcast/*.elf + *.bin + demo
```

Copy `bin/dreamcast/*.bin` to the SD card and launch each from
Dreamshell's filemanager (`make test-bin` rebuilds just the binaries). Every test shows live progress, ends with a
green `PASS` / red `FAIL` banner, waits for START on the controller,
then holds the report on screen until reset. Suggested order:
`test_ramcast` → `test_kos_coexistence` → SQ benches → rest.

> **Dreamshell: use the `.bin` files, not `.elf`.** Build them with
> `make test-bin` (needs KOS). The filemanager runs `.elf` *in-process*
> inside the live Dreamshell OS (its `exec -e` calls your `main` as a
> function: stdout can block, video re-init can hang, and the RAM audit
> starves resident threads). `.bin` (`exec -b` → `arch_exec`) takes over
> the machine cleanly, exactly like an emulator boot. At the end, hold
> A+B+X+Y+START ~0.5s to reboot back to the Dreamshell menu.

| Command | Description |
|---|---|
| `make test_client` | Builds the instrumented sample app `test_ramcast_client` |
| `make test_ipc_pc` | Runs the automated IPC integration test |
| `make ramview_cli` | Console client of RAMView (host) |
| `make ramview_gui` | Desktop GUI of RAMView (ImGui+SDL2, host) |

---

## ⚙️ Configuration

Customize via `config.mk` (copy from `config.mk.example`) or `make` flags.

| Flag | Default | Description |
|------|---------|-------------|
| `BUILD` | `release` | `release` (`-O2`) or `debug` (`-O0 -g`) |
| `USE_SH4ZAM` | `yes` | Enable SH4ZAM optimized memcpy on Dreamcast |
| `USE_SQ` | `yes` | Store Queue writes (Dreamcast only) |
| `WITH_MEM_LOGGING` | `no` | Enable `RAMCAST_LOG()` in base library (debug companion has logging always on) |

**Debug companion** (`libramcast_debug`) is built with `./ramcast pc` / `./ramcast dc`. Use `make pc` for base-only without debug lib.
---

## 📄 License
MIT License. Free for use in any Dreamcast project.

**Powering the Makroncast Quake 2 port.**

---

*Generated using AI-assisted pair programming. Validated for SH-4 architectural constraints and KallistiOS integration.*

