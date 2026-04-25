# ramcast
**High-Performance Memory Manager for Sega Dreamcast (SH-4)**

`ramcast` is a specialized memory allocator built to squeeze every drop of performance out of the Dreamcast's 16MB/32MB of main RAM. It replaces slow `malloc` calls with blazing-fast **Store Queue (SQ)** burst writes and provides a robust **Island System** for managing game subsystems.

---

## 🚀 Features

- **Store Queue Power**: `Mem_ZeroSQ` and `Mem_CopySQ` utilize the SH-4's 32-byte Write Combine Buffer to maximize bus throughput (**~800 MB/s**).
- **Island Architecture**: Carve out dedicated memory pools (Islands) for levels, renderers, or audio buffers. Resetting an island is O(1).
- **Tag System**: Group allocations by `RC_TAG_LEVEL`, `RC_TAG_ENEMY`, etc., and free them all instantly with `Mem_FreeTag()`.
- **Entity Container**: A high-performance, handle-based entity manager with O(1) removals (Swap-and-Pop) and automatic defragmentation.
- **Multi-Target Support**:
	- `RAMCAST_TARGET=hardware`: Unlocks `synco`, `ocbi`, and full SQ performance for real Dreamcast hardware.
	- `RAMCAST_TARGET=emulator`: Optimized for Flycast/Redream. Uses SQ but skips slow synchronization barriers.
	- `RAMCAST_TARGET=generic`: Safe C-standard fallbacks. No SH-4 specific instructions.
	- `PLATFORM_PC`: **(New)** Native Linux/Host version. Uses system `malloc` with the same Island API. Perfect for GDB/Valgrind debugging on the host.
- **Safety First**: Optional canary guards (`0xDEADBEEF`) detect buffer overflows instantly.

![Store Queue Benchmark](docs/sq_bench.png)


*Benchmark running on Flycast with `RAMCAST_TARGET=emulator` - 187 MB/s throughput!*

---

## 📋 Requirements
- **KallistiOS (KOS) 2.x**: Installed and configured (`source environ.sh`).
- **SH-4 Toolchain**: GCC (standard KOS setup).

## 🛠️ Usage

### 1. Installation (KOS Addons)
To install `ramcast` into your KallistiOS environment:

```bash
# Clone the repository
git clone https://github.com/Shockblast/ramcast
cd ramcast

# Build for Dreamcast and Install
make clean
make install

# Build for PC (Native Host)
./ramcast pc
```

This will generate the following library variants in `lib/` (and install DC variants in `$KOS_BASE/addons/lib/dreamcast/`):
- `libramcast.a` (Hardware variant)
- `libramcast_emu.a` (Emulator variant)
- `libramcast_std.a` (Standard/Generic variant)
- `libramcast_pc.a` (Native PC 16MB variant)
- `libramcast_pc32.a` (Native PC 32MB variant)

Headers will be copied to `$KOS_BASE/addons/include/`.

### 2. Linking in Your Project
Add the desired `ramcast` variant to your project's `Makefile`. Usually, you'll want to link against the variant that matches your current target:

```makefile
# Example: Linking the emulator-optimized version
KOS_LIBS += -lramcast_emu
```

### 3. Code Example

```c
#include <ramcast.h>

int main() {
		// 1. Initialize the system (Claims all free RAM)
		Mem_Init();

		// 2. Create an Island for Level Data
		mem_island_t level_pool = Mem_CreateIsland("Level1", MEM_MB(2), RC_TAG_LEVEL);

		// 3. Allocate from the Island (Lightning Fast!)
		void *buffer = Mem_IslandAlloc(level_pool, MEM_KB(64));

		// 4. Use Hardware Accelerated Zeroing
		Mem_ZeroSQ(buffer, MEM_KB(64));


		// 5. When level is done, reset instantly (O(1))
		Mem_ResetIsland(level_pool);

		return 0;
}
```

---

## ⚙️ Configuration

You can customize `ramcast` by editing `config.mk` or passing flags to `make`.
> **Pro Tip**: Copy `config.mk.example` to `config.mk` to override options locally without modifying tracked files.

| Flag               | Default    | Description                                                           |
| ------------------ | ---------- | --------------------------------------------------------------------- |
| `RAMCAST_TARGET`   | `emulator` | Target platform: `hardware`, `emulator`, or `generic`.                |
| `WITH_32MB_RAM`   | `no`       | Target 32MB RAM mod (affects pool sizing on DC and PC).               |
| `WITH_GUARDS`      | `yes`      | Enables memory corruption detection (Canaries).                       |
| `DEBUG`            | `no`       | Builds with debug symbols (`-g`).                                     |
| `WITH_MEM_LOGGING` | `no`       | Enables verbose memory logging (significant performance impact).       |

---

## 📄 License
MIT License. Free for use in any Dreamcast project.

**Powering the Makroncast Quake 2 port.**

---

*Generated using AI-assisted pair programming. Validated for SH-4 architectural constraints and KallistiOS integration.*

