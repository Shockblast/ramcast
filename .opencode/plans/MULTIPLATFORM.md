# ramcast — Plan de Multiplataforma

## Objetivo
Migrar el código específico de plataforma (Dreamcast y Linux) a `src/platform/` y reorganizar `include/` en carpetas por ámbito (público vs interno), estableciendo una capa de abstracción limpia con verificador de toolchain.

No se agregan Windows/macOS todavía — solo reorganizar lo existente.

**Nota:** Durante la refactorización la rama estará rota (no compilará) hasta completar cada fase. Es un repo privado, el único consumidor es makroncast que se actualizará después.

---

## 1. Estructura de Archivos

```
include/ramcast/
├── ramcast.h              ← Master header (incluye TODO: público + interno + dispatch)
├── memory.h               ← API pública
├── entity.h               ← API pública
├── asset.h                ← API pública
├── internal/              ← TODO lo interno (no público)
│   ├── cache.h            ← dispatch → dreamcast/internal/cache.h o linux/internal/cache.h
│   ├── lock.h             ← dispatch → dreamcast/internal/lock.h o linux/internal/lock.h
│   ├── file.h             ← dispatch → dreamcast/internal/file.h o linux/internal/file.h
│   ├── io.h               ← dispatch → dreamcast/internal/io.h o linux/internal/io.h
│   ├── time.h             ← dispatch → dreamcast/internal/time.h o linux/internal/time.h
│   ├── config.h           ← RAM_BASE_ADDRESS, STACK_SAFETY_MARGIN (desde config.h actual)
│   ├── types.h            ← mem_strategy_t, mem_type_t, tags (desde types.h actual)
│   ├── canary.h           ← GUARD_PATTERN, MEM_CANARY_VALUE (desde canary.h actual)
│   └── audit.h            ← ram_audit (desde audit.h actual)
├── dreamcast/
│   └── internal/
│       ├── cache.h        ← SH4_CACHE_LINE=32, RAM_BASE=0x8c000000, macros de align
│       ├── lock.h         ← ram_irq_disable/restore
│       ├── file.h         ← fs_open/read/close (KOS)
│       ├── io.h           ← dbgio_printf + cache ops (ram_cache_inval, etc.)
│       ├── time.h         ← timer_ns_gettime64
│       └── sh4.h          ← SQ registers, QACR, prefetch, barriers (puro SH-4)
└── linux/
    └── internal/
        ├── cache.h        ← cache line 64 (x86-64) / 32 (x86 -m32), RAM_BASE=0
        ├── lock.h         ← pthread_mutex
        ├── file.h         ← stdio (fopen/fread/fclose)
        ├── io.h           ← printf
        └── time.h         ← clock_gettime(CLOCK_MONOTONIC)

src/
├── platform/
│   ├── dreamcast/
│   │   ├── mem.c          ← sbrk + _arch_mem_top (desde audit.c)
│   │   └── core.S         ← SQ flush asm (desde src/sh4/core.S)
│   └── linux/
│       └── mem.c          ← mmap (desde audit.c, reemplaza posix_memalign)
├── core.c                  ← sin cambios de lógica: Mem_Init, Mem_CopySQ, etc.
├── island.c                ← portable
├── managed.c               ← portable
├── stats.c                 ← migrar dbgio_printf/sbrk → internal/io.h + mem backend
├── audit.c                 ← reducir: lógica común, delega a mem backend
├── entity.c                ← portable
├── asset.c                 ← migrar fs_open/fopen → internal/file.h
└── ramcast_internal.h      ← DESAPARECE: su contenido migra a internal/lock.h, internal/types.h

tests/
├── test_ramcast.c          ← multiplataforma
├── test_alignment.c        ← multiplataforma
├── test_islands.c          ← multiplataforma
├── test_stack_config.c     ← multiplataforma
├── test_erase.c            ← multiplataforma
├── test_entities.c         ← multiplataforma
├── test_assets.c           ← multiplataforma
├── test_bench.c            ← multiplataforma (timer abstraído)
├── test_stress.c           ← multiplataforma (timer abstraído)
├── test_entity_bench.c     ← multiplataforma (timer abstraído)
├── test_external_pressure.c← multiplataforma (sin mallinfo)
└── dreamcast/
    ├── test_sq_bench.c     ← solo Dreamcast
    ├── test_sq_stress.c    ← solo Dreamcast
    └── test_kos_coexistence.c ← solo Dreamcast

tools/
└── check_reqs.sh           ← Verificador de toolchain
```

---

## 2. Dispatching

```c
// include/ramcast/internal/cache.h
#pragma once
#if defined(PLATFORM_DREAMCAST)
#  include "dreamcast/internal/cache.h"
#elif defined(PLATFORM_LINUX)
#  include "linux/internal/cache.h"
#else
#  error "Unknown platform"
#endif
```

Cada header de dispatch sigue el mismo patrón. `ramcast.h` incluye todos los dispatch headers + los públicos.

```c
// include/ramcast/ramcast.h
#pragma once
#include "internal/cache.h"
#include "internal/lock.h"
#include "internal/file.h"
#include "internal/io.h"
#include "internal/time.h"
#include "internal/config.h"
#include "internal/types.h"
#include "internal/canary.h"
#include "internal/audit.h"
#include "memory.h"
#include "entity.h"
#include "asset.h"
```

**Cada archivo `.c` solo hace `#include <ramcast/ramcast.h>`** y obtiene todo.

- Flag de compilación: `-Iinclude` (apunta al directorio padre, el include resuelve como `<ramcast/ramcast.h>`)
- Coincide con el path instalado: el mismo include funciona en build y en sistema
- Los sub-includes dentro de `ramcast.h` usan paths relativos tipo `"internal/cache.h"` (resuelve contra `include/ramcast/`)

---

## 3. Código a Migrar

### 3.1. File moves (solo cambiar ruta, sin tocar contenido)

| Actual | Nuevo |
|--------|-------|
| `include/ramcast.h` | `include/ramcast/ramcast.h` (y se expande) |
| `include/memory.h` | `include/ramcast/memory.h` |
| `include/entity.h` | `include/ramcast/entity.h` |
| `include/asset.h` | `include/ramcast/asset.h` |
| `include/config.h` | `include/ramcast/internal/config.h` |
| `include/types.h` | `include/ramcast/internal/types.h` |
| `include/canary.h` | `include/ramcast/internal/canary.h` |
| `include/audit.h` | `include/ramcast/internal/audit.h` |
| `src/sh4/core.S` | `src/platform/dreamcast/core.S` |

### 3.2. Splits (un archivo → varios)

#### `include/sh4.h` → se desglosa en `include/ramcast/dreamcast/internal/`

- `dreamcast/internal/sh4.h` ← SQ registers (`SH4_SQ_BASE`, `QACR0/1`), `ram_sq_flush`, `MEM_BARRIER`, prefetch (SH-4 puro, **sin guards de plataforma**)
- `dreamcast/internal/cache.h` ← `RAMCAST_CACHE_LINE=32`, `RAMCAST_ALIGN_32`, `RAMCAST_IS_ALIGNED`
- `dreamcast/internal/lock.h` ← `ram_irq_disable()`, `ram_irq_restore()`
- `dreamcast/internal/io.h` ← `ram_cache_inval()`, `ram_cache_wback_inval()`, `ram_cache_wback()`

#### `src/ramcast_internal.h` → DESAPARECE (contenido repartido)

| Contenido | Destino |
|-----------|---------|
| structs (`mem_block_s`, `mem_island_s`) | `include/ramcast/internal/types.h` |
| `RAMCAST_LOCK`, `RAMCAST_UNLOCK`, `MANAGED_LOCK`, `MANAGED_UNLOCK` | `include/ramcast/internal/lock.h` |
| `RAMCAST_ISLAND_ALIGN`, `RAMCAST_ALLOC_ALIGN`, `ISLAND_GUARD_SIZE` | `include/ramcast/internal/cache.h` |
| `#define MEM_CANARY_ENABLED`, `MEM_CANARY_VALUE`, `MEM_CANARY_SIZE` | `include/ramcast/internal/canary.h` |
| `mem_set_fast()`, `mem_copy_fast()` | `include/ramcast/internal/cache.h` |

### 3.3. Code migrations (cambiar llamadas internas)

| Archivo | Cambio |
|---------|--------|
| `src/audit.c` | Extraer backend: `src/platform/dreamcast/mem.c` (sbrk) + `src/platform/linux/mem.c` (mmap). `audit.c` queda como wrapper que llama al backend |
| `src/stats.c` | `dbgio_printf` → `RAMCAST_PRINTF`; `sbrk(0)` → `ramcast_mem_break()`; `_arch_mem_top` → `ramcast_mem_top()` |
| `src/asset.c` | `fs_open/read/close` → `RAMCAST_FILE_OPEN/READ/CLOSE`; `fopen/read/close` → mismos macros (stdio) |

---

## 4. Renombrado de Macros a `RAMCAST_*`**

Unificar el prefix a `RAMCAST_*` para todo el código. Se hace dentro de la refactorización, archivo por archivo.

| Actual | Nuevo | Define en |
|--------|-------|----------|
| `SH4_CACHE_LINE` | `RAMCAST_CACHE_LINE` | dreamcast/internal/cache.h / linux/internal/cache.h |
| `MEM_ALIGN_32(x)` | `RAMCAST_ALIGN_32(x)` | dispatch: internal/cache.h |
| `MEM_IS_ALIGNED(p,a)` | `RAMCAST_IS_ALIGNED(p,a)` | dispatch: internal/cache.h |
| `MEM_ALIGN_UP(p,a)` | `RAMCAST_ALIGN_UP(p,a)` | dispatch: internal/cache.h |
| `MEM_ALIGN_SIZE(s,a)` | `RAMCAST_ALIGN_SIZE(s,a)` | dispatch: internal/cache.h |
| `MEM_ISLAND_ALIGN` | `RAMCAST_ISLAND_ALIGN` | dispatch: internal/cache.h |
| `MEM_ALLOC_ALIGN` | `RAMCAST_ALLOC_ALIGN` | dispatch: internal/cache.h |
| `ISLAND_GUARD_SIZE` | `RAMCAST_ISLAND_GUARD_SIZE` | dispatch: internal/cache.h |
| `RAM_BASE_ADDRESS` | `RAMCAST_RAM_BASE` | dreamcast/internal/cache.h / linux/internal/cache.h |
| `STACK_SAFETY_MARGIN` | `RAMCAST_STACK_MARGIN` | dreamcast/internal/cache.h / linux/internal/cache.h |
| `WITH_SH4ZAM` | `RAMCAST_USE_SH4ZAM` | ramcast.h (define por Makefile) |
| `MEM_CANARY_ENABLED` | `RAMCAST_CANARY_ENABLED` | dispatch: internal/canary.h |
| `MEM_CANARY_VALUE` | `RAMCAST_CANARY_VALUE` | dispatch: internal/canary.h |
| `MEM_CANARY_SIZE` | `RAMCAST_CANARY_SIZE` | dispatch: internal/canary.h |
| `GUARD_PATTERN` | `RAMCAST_GUARD_PATTERN` | dispatch: internal/canary.h |
| `MEM_ATTR_INLINE` | `RAMCAST_INLINE` | dispatch: internal/cache.h (portabilidad) |
| `MEM_ATTR_COLD` | `RAMCAST_COLD` | dispatch: internal/cache.h |
| `MEM_ATTR_HOT` | `RAMCAST_HOT` | dispatch: internal/cache.h |
| `MEM_UNLIKELY(x)` | `RAMCAST_UNLIKELY(x)` | dispatch: internal/cache.h |
| `MEM_LIKELY(x)` | `RAMCAST_LIKELY(x)` | dispatch: internal/cache.h |
| `RAMCAST_LOG(...)` | se mantiene | (ya usa RAMCAST_) |
| `RAMCAST_ERROR(...)` | se mantiene | (ya usa RAMCAST_) |
| `PLATFORM_PC` | se mantiene | (define del Makefile, no de la lib) |
| `PLATFORM_DREAMCAST` | **nuevo** | se agrega para reemplazar `#ifndef PLATFORM_PC` |

**Estrategia:** Cada archivo que se mueva o toque durante la refactorización se actualiza con los nuevos nombres. No se hace un rename masivo aparte.

---

## 5. Macros de Plataforma

```makefile
# Makefile: auto-detección
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
  PLATFORM_CFLAGS += -DPLATFORM_LINUX
endif
# PLATFORM_PC se mantiene como alias temporal para compatibilidad
PLATFORM_CFLAGS += -DPLATFORM_PC

# HW (Dreamcast): KOS_CFLAGS define -DPLATFORM_DREAMCAST
HW_CFLAGS += -DPLATFORM_DREAMCAST
```

**Ruta de migración:** `#ifdef PLATFORM_PC` → `#ifdef PLATFORM_LINUX` (en el código que es Linux-específico). El código que es genéricamente "no-Dreamcast" puede migrar a `#ifndef PLATFORM_DREAMCAST`.

---

## 6. Backend de Memoria Linux: `mmap` en vez de `posix_memalign`

```c
// src/platform/linux/mem.c
#include <sys/mman.h>
#include <unistd.h>

void *platform_mem_reserve(size_t size, size_t align);
```

**Ventajas:**
- Funciona en macOS y BSD
- No depende de `sbrk` (obsoleto en POSIX)
- Memoria liberable con `munmap`

El pool de `Mem_Init` en PC actual usa `posix_memalign` → se reemplaza por `platform_mem_reserve()`.

```c
// src/platform/dreamcast/mem.c
void *platform_mem_reserve(size_t size, size_t align);
int    platform_mem_get_break(uintptr_t *out);
int    platform_mem_get_top(uintptr_t *out);
```

DC implementa con `sbrk` + `_arch_mem_top` (sin cambios funcionales).

---

## 7. Verificador de Toolchain (`tools/check_reqs.sh`)

```
tools/check_reqs.sh [dreamcast|pc|pc32|all]
```

| Flag | Verifica |
|------|----------|
| `dreamcast` | `KOS_BASE`, `sh-elf-gcc`, `make` |
| `pc` | `gcc` (o `cc`), `ar`, `pthread`, `make` |
| `pc32` | Todo lo de `pc` + `gcc -m32` compila un snippet |
| `all` | Todo lo anterior |

Target en Makefile:
```makefile
check:
	@tools/check_reqs.sh $(or $(filter dreamcast pc pc32 all,$(MAKECMDGOALS)),all)
```

---

## 8. Tests

Los tests que solo dependen de `timer_ns_gettime64` se migran a usar `ramcast/internal/time.h`:

```c
// include/ramcast/internal/time.h
#if defined(PLATFORM_DREAMCAST)
#  include <arch/timer.h>
#  define PLATFORM_GETTIME()  timer_ns_gettime64()
#elif defined(PLATFORM_LINUX)
#  include <time.h>
static inline uint64_t platform_gettime(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}
#  define PLATFORM_GETTIME()  platform_gettime()
#endif
```

Tests puramente Dreamcast (SQ) se mueven a `tests/dreamcast/` y solo se compilan con `make test` (no `make test_pc`).

`test_external_pressure.c`: eliminar dependencia de `mallinfo` (Linux-only) y usar `PLATFORM_GETTIME()`.

---

## 9. Orden de Implementación

### Fase 1: Directorios + moves triviales (sin renombrar todavía)

1. **Crear estructura de directorios**
   - `include/ramcast/`, `include/ramcast/internal/`
   - `include/ramcast/dreamcast/internal/`, `include/ramcast/linux/internal/`
   - `src/platform/dreamcast/`, `src/platform/linux/`
   - `tests/dreamcast/`

2. **Mover headers** (públicos + internos, solo cambiar ruta)
   - `include/memory.h`     → `include/ramcast/memory.h`
   - `include/entity.h`     → `include/ramcast/entity.h`
   - `include/asset.h`      → `include/ramcast/asset.h`
   - `include/config.h`     → `include/ramcast/internal/config.h`
   - `include/types.h`      → `include/ramcast/internal/types.h`
   - `include/canary.h`     → `include/ramcast/internal/canary.h`
   - `include/audit.h`      → `include/ramcast/internal/audit.h`
   - `include/ramcast.h`    → `include/ramcast/ramcast.h` (placeholder)

3. **Mover `src/sh4/core.S`** → `src/platform/dreamcast/core.S`

4. **Revisar que `make pc` y `make dc` compilan** con los moves solos (usa `-Iinclude/ramcast`)

### Fase 2: Dispatch headers + renombrado RAMCAST_*

5. **Crear dispatch headers** (todos juntos, mismo patrón)
   - `include/ramcast/internal/cache.h`  (dispatch: dreamcast/internal/cache.h o linux/internal/cache.h)
   - `include/ramcast/internal/lock.h`   (dispatch)
   - `include/ramcast/internal/file.h`   (dispatch)
   - `include/ramcast/internal/io.h`     (dispatch)
   - `include/ramcast/internal/time.h`   (dispatch)

6. **Crear headers específicos** (todos juntos, mismos que el paso 5)

   **Dreamcast:**
   - `include/ramcast/dreamcast/internal/cache.h` ← `RAMCAST_CACHE_LINE=32`, macros align, `RAMCAST_RAM_BASE=0x8c000000`
   - `include/ramcast/dreamcast/internal/lock.h` ← `ram_irq_disable/restore`
   - `include/ramcast/dreamcast/internal/io.h` ← `ram_cache_inval/wback`, `dbgio_printf` como `RAMCAST_PRINTF`
   - `include/ramcast/dreamcast/internal/time.h` ← `timer_ns_gettime64` como `RAMCAST_GETTIME`
   - `include/ramcast/dreamcast/internal/sh4.h` ← SQ registers, QACR, prefetch, barriers (sin guards)

   **Linux:**
   - `include/ramcast/linux/internal/cache.h` ← `RAMCAST_CACHE_LINE=64` (o 32 con -m32), `RAMCAST_RAM_BASE=0`
   - `include/ramcast/linux/internal/lock.h` ← `pthread_mutex`
   - `include/ramcast/linux/internal/file.h` ← stdio (`RAMCAST_FILE_OPEN/READ/CLOSE`)
   - `include/ramcast/linux/internal/io.h` ← `printf` como `RAMCAST_PRINTF`
   - `include/ramcast/linux/internal/time.h` ← `clock_gettime` como `RAMCAST_GETTIME`

7. **Desglosar `include/sh4.h`** → su contenido se reparte entre los 5 archivos de `dreamcast/internal/` creados arriba. El archivo `include/sh4.h` original se elimina.

8. **Migrar `src/ramcast_internal.h`** → su contenido se reparte:
   - `internal/types.h` ← structs (`mem_block_s`, `mem_island_s`)
   - `internal/lock.h` ← `RAMCAST_LOCK`, `RAMCAST_UNLOCK`
   - `internal/cache.h` ← `RAMCAST_ISLAND_ALIGN`, `RAMCAST_ALLOC_ALIGN`
   - `internal/canary.h` ← `MEM_CANARY_ENABLED` → `RAMCAST_CANARY_ENABLED`
   El archivo `ramcast_internal.h` original se elimina.

9. **Renombrar macros** en todos los archivos tocados (`.c` y `.h`) según la tabla de la sección 4. Se hace dentro de este paso, no aparte.

10. **Verificar** `make pc` (debe fallar por includes desactualizados — se arregla en fase 3)

### Fase 3: Actualizar includes en los .c

11. **Actualizar `include/ramcast/ramcast.h`** como master que incluye TODO:
    ```c
    #include "internal/cache.h"
    #include "internal/lock.h"
    #include "internal/file.h"
    #include "internal/io.h"
    #include "internal/time.h"
    #include "internal/config.h"
    #include "internal/types.h"
    #include "internal/canary.h"
    #include "internal/audit.h"
    #include "memory.h"
    #include "entity.h"
    #include "asset.h"
    ```

12. **Actualizar todos los `.c`** → reemplazar includes existentes por `#include <ramcast/ramcast.h>`

13. **Actualizar Makefile**:
    - Rutas: `-Iinclude` en todos los CFLAGS
    - Auto-detección de plataforma: `-DPLATFORM_LINUX` en PC, `-DPLATFORM_DREAMCAST` en DC
    - Mantener `-DPLATFORM_PC` como alias temporal
    - Agregar `make check`
    - Actualizar rutas de objetos (src/platform/...)
    - **Renombrar targets de instalación:**
      - `install_dc` → `install_dreamcast`
      - `install_pc` → `install_linux`
      - `install_pc32` → `install_linux32`
      - Mantener aliases compatibles (`install_dc`, `install_pc` como phony que llaman al nuevo nombre)
    - **Actualizar reglas de instalación:**
      - `cp $(INC_DIR)/*.h` → `cp -r $(INC_DIR)/ramcast/*` para preservar subdirectorios (`internal/`, `dreamcast/`, `linux/`)

14. **Verificar** `make pc` y `make dc` — deben compilar limpio

### Fase 4: Code migrations + tests

15. **Migrar backend de memoria en `src/audit.c`**
    - Extraer `sbrk` + `_arch_mem_top` → `src/platform/dreamcast/mem.c`
    - Extraer `posix_memalign` → `src/platform/linux/mem.c` (usando `mmap`)
    - `audit.c` queda como wrapper que llama al backend

16. **Migrar `src/stats.c`**
    - `dbgio_printf` → `RAMCAST_PRINTF`
    - `sbrk(0)` → `ramcast_mem_break()`
    - `_arch_mem_top` → `ramcast_mem_top()`

17. **Migrar `src/asset.c`**
    - `fs_open/read/close` → `RAMCAST_FILE_OPEN/READ/CLOSE`
    - `fopen/fread/fclose` → mismos macros

18. **Crear `tools/check_reqs.sh`** con soporte para `dreamcast`, `pc`, `pc32`, `all`

19. **Reorganizar tests**
    - Mover `test_sq_bench.c`, `test_sq_stress.c`, `test_kos_coexistence.c` a `tests/dreamcast/`
    - Migrar `timer_ns_gettime64` → `RAMCAST_GETTIME` en tests multiplataforma
    - Eliminar `mallinfo` de `test_external_pressure.c`

### Fase 5: Verificación final

20. **Verificar** `make pc`, `make pc32`, `make dc`, `make test_pc`, `make check`

---

## 10. Lo que NO cambia

### API pública
- Ninguna función pública cambia su firma: `Mem_Init`, `Mem_InitEx`, `Mem_Alloc`, `Mem_Free`, `E_CreateContainer`, `E_SpawnEntity`, `Asset_Load`, etc.
- Los headers instalables (`include/ramcast/memory.h`, `entity.h`, `asset.h`) solo cambian de ruta, no de contenido.
- Cualquier código que hoy usa `<ramcast.h>` o `<ramcast/memory.h>` sigue funcionando (con la nueva ruta de install).

### Lógica interna (sin cambios algorítmicos)
- `src/core.c` — Mem_ZeroSQ, Mem_CopySQ, Mem_Set32, Mem_Init, Mem_InitEx. **Sí cambian todos los includes** (apuntan a `ramcast/...`), pero la lógica no se toca.
- `src/island.c` — sin cambios
- `src/managed.c` — sin cambios (aunque los macros que usa se renombran: `MEM_ALIGN_32` → `RAMCAST_ALIGN_32`, etc.)
- `src/entity.c` — sin cambios
- `src/asset.c` — lógica de dedup/cache intacta; solo se abstraen las 3 llamadas a file I/O

### Tests (matiz importante)
- Los tests multiplataforma (`test_ramcast`, `test_alignment`, `test_islands`, etc.) **sí modifican** su inclusión de timer (`timer_ns_gettime64` → `RAMCAST_GETTIME`) y `test_external_pressure` elimina `mallinfo`. El resto de su lógica no cambia.
- Los tests DC puros (`tests/dreamcast/`) se mueven sin cambios.

### Archivos que desaparecen
| Archivo | Motivo |
|---------|--------|
| `include/sh4.h` | Desglosado en `dreamcast/internal/` (4 archivos) |
| `include/ramcast.h` | Reemplazado por `include/ramcast/ramcast.h` |
| `src/ramcast_internal.h` | Contenido repartido en `internal/types.h`, `internal/lock.h`, `internal/cache.h` |
| `src/sh4/core.S` | Movido a `src/platform/dreamcast/core.S` |
