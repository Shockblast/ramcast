# ramcast API Reference

**ramcast** is a high-performance memory allocator tailored for the Sega Dreamcast Hardware (SH-4). It provides powerful features like Memory Islands, Tagged Allocations, Store Queue optimization, and Entity Management.

---

## 🏗️ Core Memory Management

### `void Mem_Init(size_t initial_size)`
Initializes the memory system. This function must be called **once** at the start of your program.
- **initial_size**: Hint for memory scavenger. Pass `0` for auto-sizing.
- Automatically claims all available RAM between the program end and the stack.
- Sets up the "System" island.
- Initializes hardware registers (QACR) for Store Queue usage.

### `MEM_KB(x)` / `MEM_MB(x)`
Helper macros to specify memory sizes in Kilobytes or Megabytes.
- **Example**: `Mem_CreateIsland("Level", MEM_MB(2), ...)`

### `void *Mem_Alloc(size_t size)`
Legacy-style allocation (malloc replacement).
- Uses `RC_TAG_NONE`.
- Returns 32-byte aligned memory.
- **Complexity**: O(N) First-Fit (Managed Heap).

### `void *Mem_AllocTagged(size_t size, int tag)`
Allocates memory associated with a specific tag (e.g., `RC_TAG_LEVEL`, `RC_TAG_ENEMY`).
- Tags allow for bulk operations like bulk-freeing.
- **Recommended**: Use `RC_TAG_USER_BASE + X` for custom tags.

### `void Mem_Free(void *ptr)`
Frees a block allocated by `Mem_Alloc*`.
- Checks for Magic Header corruption.
- Checks Canaries (if enabled).
- Coalesces adjacent free blocks.

### `void Mem_FreeTag(int tag)`
Frees **all** blocks associated with a specific tag.
- **Note**: Only works for Managed Heap blocks, not Island allocations.

### `void Mem_EraseTag(int tag)`
**Hardware Accelerated Wipe & Free**.
- Uses SH-4 Store Queues to physically zero the memory at 6.4 GB/s.
- Invalidates cache to prevent "ghosts".
- Frees the block.
- **Use Case**: Clearing sensitive data or resetting game state securely.

---

## 🏝️ Memory Islands

Islands are isolated memory arenas perfect for subsystems (Renderer, Audio, Level).

### `mem_island_t Mem_CreateIsland(const char *name, size_t size, int tag)`
Carves out a large chunk of RAM to act as an independent pool.
- **size**: Bytes to reserve.
- **tag**: Tag for the island itself.
- **Returns**: Handle to the island.

### `void *Mem_IslandAlloc(mem_island_t island, size_t size)`
Allocates memory from an Island.
- **Complexity**: O(1) Bump Pointer.
- **Zero Overhead**: No headers, no fragmentation.
- **Restriction**: Individual blocks cannot be freed. You must reset the whole island.

### `void Mem_ResetIsland(mem_island_t island)`
Resets the island's bump pointer to zero.
- Instant "free all".
- Does not physically wipe memory (use `Mem_EraseIsland` for that).

### `void Mem_SetFallback(mem_island_t primary, mem_island_t fallback)`
Links a secondary island to handle overflows from the primary one.
- **Usage**: `Mem_SetFallback(level_pool, temp_pool);`
- If `Mem_IslandAlloc(primary)` fails due to size, it automatically tries `fallback`.
- Logs a warning when this happens so you are aware of the spillover.

### `void Mem_EraseIsland(mem_island_t island)`
**Hardware Accelerated Wipe & Reset**.
- Uses SH-4 Store Queues to blast zeros across the entire island.
- Resets the bump pointer.

---

## 👾 Entity System

A specialized container for game objects (Entities). Optimized for iteration and O(1) removal.

### `e_container_t E_ContainerInit(const e_config_t *config)`
Creates an Entity Container backed by its own Island.
- **config**: Struct defining `max_entities`, `entity_size`, etc.

### `e_handle_t E_SpawnEntity(e_container_t container)`
Reserves a slot for a new entity.
- **Returns**: A safe `Handle` (not a pointer). Handles persist even if the entity moves in memory.

### `void E_FreeEntity(e_container_t container, e_handle_t handle)`
Removes an entity.
- **Swap-and-Pop**: Moves the last entity into the hole of the removed one to keep memory contiguous.
- **Smart Update**: Updates internal maps so that handles to the moved entity remain valid.
- **Automatic Invalidation**: Uses `ram_cache_inval` to ensure CPU sees the move.

### `void *E_HandleToPtr(e_container_t container, e_handle_t handle)`
Resolves a handle to a raw pointer.
- **Complexity**: O(1).
- **Safety**: Checks Generation Counter to detect use-after-free.

---

## ⚡ Hardware Features

### Configuration (`RAMCAST_TARGET`)
Controlled via `config.mk` or `make RAMCAST_TARGET=...`.
- **`hardware`**: Enables `synco`, `ocbi`, and SQ burst writes for real console.
- **`emulator`**: Optimized for Flycast/Redream. Uses SQ but skips slow synchronization.
- **`generic`**: Safe C-standard fallbacks for max compatibility.

### Library Variants
The build system generates three separate libraries to suit different needs:
- `libramcast.a`: Full hardware optimizations.
- `libramcast_emu.a`: Emulator optimizations.
- `libramcast_std.a`: Generic fallback.

### `Mem_ZeroSQ(void *dest, size_t size)`
Zeroes memory using Store Queues. (Requires 32-byte alignment).

### `Mem_CopySQ(void *dest, const void *src, size_t size)`
Copies memory using Store Queues. (Prefetch + Burst Write).

---

## 📊 Statistics

### `void Mem_Stats(void)`
Prints a formatted report of memory usage, including:
- Total RAM available.
- Stack Safety Margin.
- Per-Island breakdown.
- Managed Heap fragmentation.
