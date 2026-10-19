# AGENTS.md — Guía de IA para ramcast

## Visión general

**ramcast** es un gestor de memoria de alto rendimiento para **Sega Dreamcast** (CPU SH-4). Licencia MIT. Autor: Daniel Espinosa (Shockblast). Usado en el port de Quake 2 (Makroncast).

- **Lenguaje:** C99/C11 con extensiones GNU (`__attribute__`, `__builtin_expect`)
- **Assembly:** SH-4 (`src/platform/dreamcast/core.S`) — instrucción `PREF` con workaround de errata
- **Build:** GNU Make + script `./ramcast` (wrapper de podman para toolchain KOS)
- **Testing:** programas C autocontenidos con `assert()` (sin framework externo)
- **Dual-target:** Dreamcast (hardware real/emulador) + Linux (GDB/Valgrind)

**Propósito principal:** Reemplazar `malloc`/`free` con operaciones aceleradas por hardware usando **Store Queue (SQ)** del SH-4 (ráfagas de 32 bytes, write-combine, ~800 MB/s). Ni islas ("islands") son pools de memoria pre-carved con bump allocation O(1).

## Build

**Entry point recomendado:** `./ramcast pc` (para Linux 64-bit con debug companion).

**Targets principales:**

| Comando | Descripción |
|---|---|
| `make pc` | Base library Linux 64-bit → `lib/libramcast_pc.a` |
| `make debug_pc` | Base + debug companion → `lib/libramcast_pc.a` + `lib/libramcast_debug_pc.a` |
| `make test_pc` | Compila y ejecuta tests en PC |
| `make test_debug_pc` | Compila y ejecuta tests del debug companion |
| `make demo_pc` | Compila y ejecuta demo |
| `make test_ipc_pc` | Test de integración del servidor IPC |
| `make test_client` | Compila la app de prueba `bin/linux/test_ramcast_client` |
| `make ramview_cli` | Compila el cliente de consola RAMView (host) |
| `make ramview_gui` | Compila la GUI RAMView (ImGui+SDL2, host; requiere `libsdl2-dev`) |
| `make dc` / `make debug_dc` | Dreamcast (requiere KOS) → `lib/libramcast_dc.a` + debug |
| `make config` | Muestra configuración actual |
| `make check` | Verifica toolchain |
| `make clean` | Elimina `build/`, `bin/`, `lib/` |

**Flags de `config.mk`** (copiar de `config.mk.example`):

| Flag | Default | Descripción |
|---|---|---|
| `BUILD` | `release` | `release` (`-O2`) o `debug` (`-O0 -g`) |
| `USE_SH4ZAM` | `yes` | SH4ZAM memcpy en Dreamcast |
| `USE_SQ` | `yes` | Store Queue writes (Dreamcast) |
| `WITH_MEM_LOGGING` | `no` | Habilita `RAMCAST_LOG()` en librería base |

**PC:** compila con `gcc` (nativo). **PC 32-bit:** `make pc32`, `make debug_pc32` (-m32). **Dreamcast:** `sh-elf-gcc` via KOS.

La debug companion **siempre** compila con `WITH_MEM_LOGGING=1` (forzado en Makefile:250, 269, 295).

## Estructura del código

```
include/ramcast/
  ramcast.h              → master public header (incluye todo)
  memory.h               → API pública: Mem_Alloc, Mem_Free, Mem_CreateIsland, etc.
  ramcast_debug.h        → API del debug companion
  internal/              → headers internos (types, cache, canary, lock, io, etc.)
    buffer.h             → struct ramcast_buffer_s, tipos de buffer
  dreamcast/internal/    → headers específicos de Dreamcast (SH-4, cache 32B, IRQ lock)
  linux/internal/        → headers específicos de Linux (pthread lock, cache emulada)
src/
  core.c                 → estado global + Mem_Init + Internal Island (1MB)
  island.c               → create/alloc/clear/erase/destroy de islas + lock/unlock
  buffer.c               → API de buffers con nombre (STATIC/DYNAMIC)
  region.c               → API de regiones con nombre (desglose jerárquico, Fase 2)
  managed.c              → managed heap: alloc/free/realloc/tags (doubly-linked free-list, first-fit)
  stats.c                → Mem_Stats, Mem_DumpMap, Mem_Check (integridad completa)
  debug_stubs.c          → stubs débiles no-op para todos los hooks de debug
  debug/                 → implementaciones fuertes del debug companion
    debug.c              → hooks de ciclo de vida
    log.c                → sistema de logging (niveles, salidas múltiples)
    canary.c             → canary write/verify/report
    track.c              → tracking de alloc/free (hash table 65536 buckets)
    crash.c              → post-mortem crash dump
    guard.c              → verificación de guards en islas
    snapshot.c           → Mem_DebugSnapshot: core dump binario (PC)
    ipc.c                → servidor IPC (RAMView): socket Unix/TCP, métricas/eventos, control; handler GET_TREE (Fase 2: árbol jerárquico de regiones con nombre)
  platform/
    dispatch.c           → ruteo platform_mem_* → dc_* o linux_* (#ifdef PLATFORM_*)
    dreamcast/           → sbrk, IRQ lock, SQ hardware, SH-4 asm
    linux/               → posix_memalign, pthread mutex, fallbacks memset/memcpy
tests/                   → tests multiplataforma
tests/dreamcast/         → tests solo Dreamcast
examples/demo.c          → demo de todas las features
docs/API.md              → referencia de API
docs/PORTING.md          → guía de port a nuevas plataformas
```

## Convenciones

**Naming:**
- API pública: `Mem_*` (ej. `Mem_Alloc`, `Mem_CreateIsland`)
- Tipos: `ramcast_*_t` (ej. `ramcast_island_t`, `ramcast_block_t`)
- Estructuras internas: `ramcast_*_s` (ej. `ramcast_island_s`)
- Constantes: `RAMCAST_*` (macros), `RC_*` (alias públicos), `RC_TAG_*`
- Funciones internas de plataforma: `dc_*` (Dreamcast), `linux_*` (Linux)
- Dispatch: `platform_*` (ej. `platform_mem_reserve`)
- Debug interno: `ramcast_debug_*`
- Archivos: `snake_case.c`
- Include guards: `RAMCAST_<PATH>_H`

**Código:**
- Alineación a 32 bytes obligatoria (`RAMCAST_ALIGNAS_SIZE(32)`)
- Branch prediction: `RAMCAST_LIKELY(x)`, `RAMCAST_UNLIKELY(x)` → `__builtin_expect`
- Atributos: `RAMCAST_ATTR_HOT`, `RAMCAST_ATTR_COLD`, `RAMCAST_ATTR_MALLOC`, `RAMCAST_ATTR_NORETURN`
- Inline: `RAMCAST_INLINE` para funciones inline estáticas
- Sizes: `RAMCAST_KB(x)`, `RAMCAST_MB(x)`

**Include para usuarios:** solo `#include <ramcast.h>`. Los headers internos no deben usarse directamente.

**Backward compat:** hay aliases legacy (`mem_island_t` → `ramcast_island_t`, `ISL_STATIC` → `RAMCAST_ISL_STATIC`, etc.). En código nuevo, usar los nombres `ramcast_*` y `RC_*`.

**Auto-init:** `Mem_Alloc` y `Mem_CreateIsland` llaman a `Mem_Init` automáticamente si no se ha inicializado.

## Patrones arquitectónicos

### 1. Weak/Strong Override (Debug Companion)
- **Base library** (`src/debug_stubs.c`): define todos los hooks de debug como `__attribute__((weak))` no-ops
- **Debug companion** (`src/debug/*.c`): define implementaciones fuertes que sobreescriben los stubs al linkear
- **Resultado:** cero overhead cuando no se linkea la debug lib. Overhead solo para quienes linkean `-lramcast_debug`

### 2. Platform Dispatch
- `src/platform/dispatch.c` usa `#ifdef PLATFORM_DREAMCAST` / `PLATFORM_LINUX` para rutear a la implementación correcta
- Cada plataforma tiene su propio directorio con implementaciones

### 3. Head/Body/Tail (SQ Operations)
- Operaciones SQ requieren alineación a 32 bytes
- Parte no alineada inicial (head) → ops estándar
- Cuerpo alineado (body) → ráfagas SQ
- Parte final no alineada (tail) → ops estándar

### 4. Magic/Sentinel (Detección de Corrupción)
- Cada bloque managed tiene `RAMCAST_BLOCK_MAGIC` (0x4D454D42) y `RAMCAST_BLOCK_SENTINEL` (0xDEADBEEF)
- `Mem_Check()` verifica magia, sentinel, canario y linkage

### 5. Doubly-linked Free-list + First-fit
- Managed heap usa lista doblemente enlazada
- First-fit para asignación
- Coalescing de bloques libres adyacentes al liberar

### 6. Lock Recursivo
- Debug functions internos pueden llamar API pública que también lockea
- Solución: recursive mutex en Linux (pthread), IRQ-depth counter en Dreamcast

## Estado Global

Definido en `src/core.c`, declarado en `include/ramcast/internal/types.h`:

```c
extern uint8_t *ramcast_pool;                 // pool de memoria raw
extern size_t ramcast_pool_total;             // tamaño total del pool
extern uint8_t *ramcast_current_floor;        // bump pointer para carving de islas
extern struct ramcast_island_s *ramcast_island_head;  // lista enlazada de islas
extern struct ramcast_island_s *ramcast_island_tail;
extern ramcast_block_t *ramcast_fast_head;    // cabeza de free-list del managed heap
extern uint8_t *ramcast_managed_heap_end;     // fin de la isla System
extern size_t ramcast_stack_margin;           // margen entre pool y stack
extern int ramcast_dbg_flags;                 // bitmask de features de debug activas
```

## Debug Companion — Arquitectura Completa

### Principio de funcionamiento

La librería base (`libramcast_pc.a`) contiene **stubs débiles** en `src/debug_stubs.c` para todas las funciones de debug. Son no-ops con `__attribute__((weak))`. Cuando se linkea `libramcast_debug_pc.a` (con `--whole-archive`), sus implementaciones fuertes sobreescriben los stubs. Esto permite **cero overhead cuando no se usa debug** y **máxima instrumentación cuando se necesita**.

### Cómo linkear

```makefile
# Debug activado (orden importa: debug lib primero con --whole-archive)
LDFLAGS += -Wl,--whole-archive -lramcast_debug_pc -Wl,--no-whole-archive -lramcast_pc -pthread

# Sin debug (solo base)
LDFLAGS += -lramcast_pc -pthread
```

### Componentes

| Componente | Archivo | Flag | Descripción |
|---|---|---|---|
| **Logging** | `src/debug/log.c` | `RAMCAST_DBG_LOGGING` (0x08) | Niveles `RC_DBG_NONE`→`RC_DBG_TRACE`, salida serial/archivo/callback |
| **Canary** | `src/debug/canary.c` | `RAMCAST_DBG_CANARY` (0x01) | Escribe `0xDEADCAFE` al final de cada alloc; verifica en free + `Mem_DebugCheck` |
| **Fill patterns** | `src/debug/debug.c` | `RAMCAST_DBG_FILL` (0x02) | `0xCD` en alloc (detecta lecturas sin init), `0xFA` en free (detecta use-after-free) |
| **Tracker** | `src/debug/track.c` | `RAMCAST_DBG_TRACK` (0x04) | Hash table 65536 buckets, registra alloc/free con `__FILE__:__LINE__` para leak detection |
| **Guard** | `src/debug/guard.c` | (siempre activo si linkeado) | Verifica guards alrededor de datos de islas |
| **Crash dump** | `src/debug/crash.c` | (siempre activo si linkeado) | Snapshot completo del heap post-mortem |

### API pública del debug companion

```c
void Mem_SetDebugLevel(int level);                    // niveles: RC_DBG_NONE..RC_DBG_TRACE
void Mem_SetDebugOutput(uint32_t flags);              // RC_DBG_OUT_SERIAL, RC_DBG_OUT_FILE, RC_DBG_OUT_BOTH
void Mem_SetDebugFile(const char *path);              // ruta de archivo de log
void Mem_SetDebugCallback(void (*fn)(int, const char*)); // callback personalizado

void Mem_DebugCheck(void);           // full heap integrity scan + logging
void Mem_DebugLeakReport(void);      // lista allocs no liberadas con file:line
void Mem_DebugCanaryReport(void);    // reporta canaries corruptos
void Mem_DebugCrashDump(void);       // snapshot completo: pool, islas, heap
```

### Stubs débiles (definidos en `src/debug_stubs.c`)

Cada hook interno tiene su stub débil. Al añadir una feature nueva de debug:
1. Añadir stub débil en `src/debug_stubs.c`
2. Implementar la función fuerte en `src/debug/`
3. Llamar al hook desde la librería base (managed.c, island.c, etc.)

Stubs disponibles (todos `__attribute__((weak))`):

| Stub | Propósito |
|---|---|
| `ramcast_debug_log(level, file, line, fmt, ...)` | Log genérico con nivel |
| `ramcast_debug_panic(file, line, msg)` | Abortar con mensaje |
| `ramcast_debug_canary_set(user_data, alloc_size)` | Escribir canary al final de alloc |
| `ramcast_debug_canary_verify(user_data, alloc_size)` | Verificar canary; retorna 1=OK, 0=corrupto |
| `ramcast_debug_guard_set(addr, count)` | Escribir guard en `addr` |
| `ramcast_debug_guard_verify(addr, count, island, side)` | Verificar guard; retorna 1=OK, 0=corrupto |
| `ramcast_debug_track_alloc(ptr, size, tag, file, line)` | Registrar alloc |
| `ramcast_debug_track_free(ptr)` | Registrar free |
| `ramcast_debug_leak_dump()` | Dumpear leaks |
| `ramcast_debug_fill_init(ptr, size)` | Fill 0xCD |
| `ramcast_debug_fill_dead(ptr, size)` | Fill 0xFA |
| `ramcast_debug_lifecycle_init()` | Inicializar debug companion |
| `ramcast_debug_lifecycle_shutdown()` | Shutdown debug companion |
| `ramcast_debug_crash_dump(trigger)` | Crash dump post-mortem |
| `ramcast_debug_ipc_notify(category)` | Marca métricas como sucias (dedupe + throttle 20 Hz) |
| `ramcast_debug_ipc_event(category, ptr, size, tag, file, line)` | Empuja un evento tipado al stream IPC |

### Ciclo de vida

1. `Mem_Init` → `ramcast_debug_lifecycle_init()` → inicializa tracker, log, etc.
2. Cada `Mem_Alloc`/`Mem_AllocTagged` → `ramcast_debug_track_alloc()` + `ramcast_debug_fill_init()` + `ramcast_debug_canary_set()`
3. Cada `Mem_Free` → `ramcast_debug_canary_verify()` + `ramcast_debug_fill_dead()` + `ramcast_debug_track_free()`
4. Al final del programa → `ramcast_debug_lifecycle_shutdown()` → dump automático de leaks

## Testing

**Sin framework externo.** Cada test es un programa C autocontenido con `main()` y `assert()`.

**Tests multiplataforma** (compilan en PC y Dreamcast):
`test_ramcast.c`, `test_alignment.c`, `test_islands.c`, `test_stress.c`, `test_bench.c`, `test_erase.c`, `test_external_pressure.c`, `test_stack_config.c`, `test_sq_unaligned.c`

**Tests solo Dreamcast** (requieren KOS):
`tests/dreamcast/test_sq_bench.c`, `tests/dreamcast/test_sq_stress.c`, `tests/dreamcast/test_kos_coexistence.c`

**Test de debug companion:** `test_debug.c` → `make test_debug_pc`

**Veredicto de tests:**
- Exit code 0 = pass
- Exit code 124 (timeout 5s) = pass (para tests con loop infinito en DC)
- Cualquier otro exit code = fail

**Ejecutar tests:** `make test_pc` (PC 64-bit), `make test_debug_pc` (debug companion)

### 7. Buffer API (Named Buffers)

Abstracción de buffers con nombre sobre islands y managed heap.

**API principal:**
```c
/* STATIC: island-backed, bump alloc */
ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island, const char *name,
                                   size_t size, int tag);
/* DYNAMIC: managed-heap-backed, resizable con max_size */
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
int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size);  /* solo DYNAMIC o último STATIC */
void Mem_BufferDestroy(ramcast_buffer_t buf);

/* Navegación */
ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island);
ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf);
ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name);
int Mem_BufferCount(ramcast_island_t island);

/* Control de island en runtime */
void Mem_IslandLock(ramcast_island_t island);
void Mem_IslandUnlock(ramcast_island_t island);
```

**Estructura:**
- `ramcast_buffer_s`: header inline de ~96B (name, data, size, capacity, max_size, tag, next, epoch, type, island, magic), 32B-aligned
- STATIC: header + data inline en el island (bump). POP-LAST: al destruir el último buffer se recupera espacio
- DYNAMIC: header en Internal Island, data en managed heap vía `Mem_AllocTagged`
- Epoch: cada isla tiene un contador. Al hacer Clear/Erase, epoch++ y los buffers heredados se invalidan sin tocar memoria

**Island flags nuevos:**
- `buffer_mode` (0/1): se activa al crear el primer buffer. Si 1, la isla contiene buffers
- `locked` (0/1): `Mem_IslandLock` bloquea Create/Destroy en esa isla
- `epoch` (uint32_t): contador para invalidation por Clear/Erase

### 8. Internal Island

Recortado del techo del pool auditado en cada `Mem_Init`. Tamaño configurable
vía `RAMCAST_INTERNAL_KB` (defecto 128, 512+ para sesiones con debug companion).
Usado por:
- Debug companion: hash table del tracker, nodos del tracker, debug state
- Buffer DYNAMIC headers: vía `ramcast_internal_alloc(size, align)`

## Guías para tareas comunes

### Añadir una función pública nueva

1. Declarar en `include/ramcast/memory.h` con el prefijo `Mem_*`
2. Si necesita atributos: `RAMCAST_ATTR_MALLOC`, `RAMCAST_ATTR_HOT`, etc
3. Implementar en el `.c` correspondiente (`managed.c`, `island.c`, `stats.c`, etc.)
4. Si tiene variante con tag, nombrar `Mem_*Tagged()`
5. Documentar en `docs/API.md`
6. Añadir alias `RC_*` si es relevante en `include/ramcast/internal/types.h`
7. Mantener aliases backward-compat si existe naming legacy

### Añadir una función de debug nueva

1. Añadir stub débil en `src/debug_stubs.c` con `__attribute__((weak))`
2. Añadir declaración en `include/ramcast/ramcast_debug.h`
3. Implementar la versión fuerte en `src/debug/` (crear nuevo `.c` si es necesario)
4. Si es un nuevo `.c`, añadir a `DEBUG_OBJS` en `Makefile` (línea ~161)
5. Llamar al hook desde el punto relevante en la librería base

### Añadir un test nuevo

1. Crear `tests/test_nombre.c` con `main()` y usar `assert()` para validaciones
2. Imprimir PASS/FAIL al final
3. En PC: `#ifdef PLATFORM_LINUX` → `return 0;` al final, `#else` → `while(1);` para DC
4. Si es multiplataforma: añadir a `TEST_SRCS` en Makefile:56
5. Si es solo Dreamcast: añadir a `DC_TEST_SRCS` en Makefile:67
6. Ejecutar con `make test_pc`

### Hacer port a una nueva plataforma

Ver `docs/PORTING.md`. En resumen:
1. Crear `include/ramcast/<platform>/internal/` (cache.h, lock.h, io.h, time.h)
2. Crear `src/platform/<platform>/` (mem.c, sq.c, mutex.c, stats.c)
3. Añadir `PLATFORM_<NAME>` en `dispatch.c`
4. Añadir `OBJS_PLATFORM_<NAME>` en Makefile

### Cambiar entre release/debug build

```bash
make pc BUILD=debug        # PC con -O0 -g
make test_pc BUILD=debug   # tests con debug symbols
```

### Verificar integridad del heap

Usar `Mem_Check("checkpoint_name")` para full integrity check (aborta en corrupción). O `Mem_VerifyCanaries("label")` para scan de canaries sin abortar (retorna count de corruptos).

### Trabajar con el debug companion

El flag `ramcast_dbg_flags` (definido en `core.c`) controla qué features están activas en runtime. Es un bitmask de:
- `RAMCAST_DBG_CANARY` (0x01)
- `RAMCAST_DBG_FILL` (0x02)
- `RAMCAST_DBG_TRACK` (0x04)
- `RAMCAST_DBG_LOGGING` (0x08)

Cuando se linkea la debug companion, todos los flags se activan por defecto. Se pueden ajustar con `Mem_SetDebugLevel()` y otros setters.

