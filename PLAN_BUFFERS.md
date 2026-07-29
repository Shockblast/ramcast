# Plan: Buffer Abstraction Layer para ramcast

## Visión general

Crear una capa de **buffers con nombre** dentro de los islands de ramcast, y buffers dinámicos opcionales sobre managed heap, para facilitar debugging, evitar solapamiento de datos, y dar visibilidad a qué contiene cada island.

## Problemas que resuelve

- Hoy `Mem_IslandAlloc()` devuelve un `void*` sin metadata — no sabes qué hay en cada offset
- No hay forma de enumerar qué contiene un island sin trackeo manual externo
- Debugging requiere tools externas (GDB, hexdump)
- Solapamiento accidental: un alloc puede pisar a otro sin detección
- Sin límites: un buffer puede crecer sin control (útil tener `max_size`)

## Estado actual (sin cambios)

- Islands: bump allocator O(1) con guards (32B start/end)
- `Mem_IslandAlloc()` avanza `island->used` y devuelve puntero — nada más
- Managed heap: first-fit con lista doblemente enlazada, tags, canarios
- Debug companion: canarios post-allocation, fill patterns, tracker hash table, guards de island
- Sin abstracción de buffer ni region

## Diseño propuesto

### 1. Almacenamiento: Inline dentro del island

Cada buffer guarda un header **antes de sus datos**, dentro del mismo island:

```
[island data area]
  [buf_hdr_1] [data_1] [buf_hdr_2] [data_2] ... [free space]
                                                     ^ bump pointer
```

Razones:
- Self-contained: limpiar/destruir el island invalida todos sus buffers automáticamente
- Sin memoria externa, sin riesgo de desincronización
- Localidad de caché: header y datos juntos
- Walk secuencial: leer headers uno tras otro desde `island->base`

### 2. Tipos de buffer

```c
typedef enum {
    RAMCAST_BUF_STATIC,   /* island-backed, bump, fijo */
    RAMCAST_BUF_DYNAMIC   /* managed-heap-backed, resizable */
} ramcast_buf_type_t;
```

#### STATIC
- Allocado vía bump en un island (`Mem_BufferCreate`)
- No resizable (excepto si es el último del island)
- 0 overhead de fragmentación
- Ideal para assets con tamaño conocido en carga

#### DYNAMIC
- Allocado vía managed heap (`Mem_BufferCreateDynamic`)
- Resizable hasta `max_size` (límite duro contra fugas)
- Puede crecer/encogerse con `Mem_BufferResize`
- Ideal para datos dinámicos (streaming, cadenas, listas)

### 3. Structs

```c
#define RAMCAST_BUFFER_NAME_LEN 32
#define RAMCAST_BUFFER_MAGIC    0x42554652   /* "BUFR" */

struct ramcast_buffer_s {
    char                 name[RAMCAST_BUFFER_NAME_LEN];
    uint8_t             *data;          /* puntero a los datos (siempre 32B-alineado) */
    size_t               size;          /* tamaño actual de datos */
    size_t               capacity;      /* capacidad total reservada */
    size_t               max_size;      /* límite duro (DYNAMIC; 0 = sin límite) */
    int                  tag;           /* tag del buffer (RC_TAG_*) */
    struct ramcast_buffer_s *next;      /* siguiente buffer (STATIC) o lista global (DYNAMIC); NULL = último */
    uint32_t             epoch;         /* epoch del island al crearse; detecta clear */
    ramcast_buf_type_t   type;          /* STATIC o DYNAMIC */
    ramcast_island_t     island;        /* island owner (STATIC) o NULL (DYNAMIC) */
    uint32_t             magic;         /* RAMCAST_BUFFER_MAGIC */
} RAMCAST_ALIGNAS_SIZE(32);
```

**Nota:** no hay `force_align`. El bump allocator y la alineación del struct garantizan que `data` siempre esté alineado a 32B.

**Campos nuevos (sobre lo que no existe hoy):**

| Campo | Motivo |
|---|---|
| `next` (puntero) | Lista enlazada clásica. STATIC: apunta al siguiente buffer dentro del island. DYNAMIC: apunta al siguiente en la lista global. Validación de rango al navegar |
| `epoch` (uint32_t) | Incrementa en cada `Mem_ClearIsland`/`Mem_EraseIsland`. Si `buf->epoch != island->epoch`, el buffer está muerto. Detectable en walk sin zeroear memoria |
| `tag` (int) | Tag del buffer. Coincide con sistema de tags existente (`RC_TAG_NONE`, `RC_TAG_SYSTEM`, etc.). Agrupa buffers por tipo en debug/leak reports |
| `max_size` (size_t) | Límite duro para DYNAMIC. 0 = sin límite |
| `type` (enum) | STATIC o DYNAMIC. Explícito, sin inferencias |

**Sin cambios en `ramcast_island_s`:** los campos `type`, `strategy`, `tag` se mantienen. Solo se añaden:
- `uint32_t epoch`  — contador para Clear/Erase
- `int buffer_mode`  — flag 0/1, activado al crear el primer buffer. Indica que la isla contiene buffers encadenados
- `int locked`       — flag 0/1. Si 1, se bloquea `Mem_BufferCreate`/`Mem_BufferDestroy` en esta isla. Los buffers existentes se pueden leer/escribir normalmente

### 4. API pública

```c
/* === Creación === */

/* Crea buffer STATIC en un island (bump alloc). Retorna NULL si no hay espacio
   o si la isla está locked. tag: RC_TAG_* o usuario (>=1025). */
ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island, const char *name,
                                   size_t size, int tag);

/* Crea buffer DYNAMIC sobre managed heap. Header vive en Internal Island.
   max_size=0 sin límite. tag: RC_TAG_* o usuario. */
ramcast_buffer_t Mem_BufferCreateDynamic(const char *name, size_t initial_size,
                                          size_t max_size, int tag);

/* === Acceso === */

void          *Mem_BufferData(ramcast_buffer_t buf);
const char    *Mem_BufferName(ramcast_buffer_t buf);
size_t         Mem_BufferSize(ramcast_buffer_t buf);
size_t         Mem_BufferCapacity(ramcast_buffer_t buf);
int            Mem_BufferTag(ramcast_buffer_t buf);
ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf);
ramcast_island_t   Mem_BufferIsland(ramcast_buffer_t buf);

/* === Control de island === */

void Mem_IslandLock(ramcast_island_t island);    /* bloquea Create/Destroy en la isla */
void Mem_IslandUnlock(ramcast_island_t island);  /* permite Create/Destroy otra vez */

/* === Operaciones === */

/* Redimensionar. DYNAMIC: puede crecer/encoger. STATIC: solo si es el último del island.
   El contenido se preserva (como realloc). Crecer: nuevos bytes sin inicializar (0xCD
   con debug fill). Encoger: datos hasta new_size intactos, el resto se descarta. */
int  Mem_BufferResize(ramcast_buffer_t buf, size_t new_size);

/* Cargar datos desde un puntero */
void Mem_BufferLoad(ramcast_buffer_t buf, const void *data, size_t size);

/* Zero/fill */
void Mem_BufferZero(ramcast_buffer_t buf);
void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val);

/* Destruir. STATIC: marca inválido. Si es el último buffer, retrocede el bump pointer
   (pop-last). DYNAMIC: libera managed heap. */
void Mem_BufferDestroy(ramcast_buffer_t buf);

/* === Navegación (STATIC) === */

/* Buscar buffer por nombre en un island */
ramcast_buffer_t Mem_BufferFind(ramcast_island_t island, const char *name);

/* Iteración sobre buffers en un island */
ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island);
ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf);
int              Mem_BufferCount(ramcast_island_t island);

/* === Debug === */

/* Dump de buffers STATIC de un island */
void Mem_DumpBuffers(ramcast_island_t island);

/* Dump de todos los buffers (STATIC + DYNAMIC) */
void Mem_DumpAllBuffers(void);
```

### 5. Integración con Debug Companion

| Componente | Integración |
|---|---|
| **Logging** | `Mem_DumpBuffers(island)` loggea buffers STATIC de una isla. `Mem_DumpAllBuffers()` vuelca STATIC + DYNAMIC (todo) |
| **Canary** | Canary al final de cada buffer (`ramcast_debug_canary_set` reusado). Detecta qué buffer específico se corrompe. `Mem_BufferLoad` en debug verifica que no pise al buffer siguiente (overlap detection) |
| **Fill** | `Mem_BufferCreate` → fill init (0xCD). `Mem_BufferDestroy` → fill dead (0xFA) |
| **Tracker** | `Mem_BufferCreate`/`Destroy` trackeados con `file:line` via macro wrappers. Leak report incluye buffers + file:line. Hash table vive en la **Internal Island** (sección 9). DYNAMIC: header en Internal Island, lista global |
| **Guard** | Los guards de island (start/end) se mantienen. Los canarios por buffer son capa extra |
| **Crash dump** | `Mem_DebugCrashDump()` incluye dump de buffers STATIC + DYNAMIC |

Los hooks de debug se integran naturalmente:

```
Mem_BufferCreate →
  ramcast_debug_track_alloc(data, capacity, tag, file, line)
  ramcast_debug_fill_init(data, size)        /* 0xCD */
  ramcast_debug_canary_set(data, size)       /* DEADCAFE al final */

Mem_BufferDestroy →
  ramcast_debug_canary_verify(data, size)    /* verifica antes de destruir */
  ramcast_debug_fill_dead(data, capacity)    /* 0xFA */
  ramcast_debug_track_free(data)

Mem_BufferLoad →
  #ifdef RAMCAST_DEBUG
    ramcast_debug_bounds_check(data, size, next_buffer)
    /* Detecta overlap: si data+size pisa next_buffer->data → warn + file:line */
  #endif
  memcpy(data, src, size)

Mem_DumpBuffers / Mem_DumpAllBuffers →
  ramcast_debug_log(RC_DBG_INFO, ...)        /* lista nombre/tag/size */
```

### 6. Inline chain walking con punteros + validación de rango

Para STATIC: lista enlazada clásica con `next`. La validación de rango asegura que `next` apunte dentro del island.

Walk:
```c
Mem_BufferFirst(island):
    /* el primer buffer siempre está en island->base */
    if (island->used == 0) return NULL;
    hdr = (ramcast_buffer_t)island->base;
    if (hdr->magic == RAMCAST_BUFFER_MAGIC && hdr->epoch == island->epoch)
        return hdr;
    return NULL;

Mem_BufferNext(buf):
    if (buf->next == NULL)
        return NULL;
    /* validación de rango: next debe estar dentro del island */
    if ((uint8_t*)buf->next < (uint8_t*)buf->island->base ||
        (uint8_t*)buf->next >= (uint8_t*)buf->island->base + buf->island->used)
        return NULL;  /* puntero fuera de rango → corrupción */
    if (buf->next->magic != RAMCAST_BUFFER_MAGIC ||
        buf->next->epoch != buf->island->epoch)
        return NULL;  /* header corrupto */
    return buf->next;
```

**DYNAMIC:** headers viven en Internal Island, con una lista global:
```c
static ramcast_buffer_t dynamic_buffers_head = NULL;

Mem_BufferCreateDynamic(...):
    buf = ramcast_internal_alloc(sizeof(*buf), 32);
    buf->next = dynamic_buffers_head;
    dynamic_buffers_head = buf;
    buf->data = Mem_AllocTagged(initial_size, tag);  // managed heap
```

**Pop-last:** al destruir el último buffer (next == NULL), el bump pointer retrocede: `island->used -= ALIGN_32(sizeof(ramcast_buffer_s) + capacity)`. Si no es el último, solo se marca inválido (magia=0). Si `island->used == 0` después del pop-last, `island->buffer_mode = 0`.

### 7. Epoch: invalidación por ClearIsland

```c
/* en ramcast_island_s, nuevo campo: */
uint32_t epoch;  /* contador, arranca en 1 */

/* Mem_ClearIsland: */
island->epoch++;
island->used = 0;

/* Mem_EraseIsland: */
island->epoch++;
memset(island->base, 0, island->size);
island->used = 0;

/* En buffer walk: si buf->epoch != island->epoch, buffer inválido.
   Se salta automáticamente en First/Next/Count/Find. */
```

**Ventajas:** no tocar memoria en clear (rápido), walk detecta buffers zombies, debug puede reportar "buffer X era de epoch anterior".

### 8. Thread safety

Todas las operaciones de buffer sobre STATIC lockean el island:

```c
Mem_BufferCreate(island, ...):
    Mem_Lock(island->lock);  /* o platform_lock() */
    /* bump alloc */
    Mem_Unlock(island->lock);

Mem_BufferFirst/Next/Find/Count(island):
    Mem_Lock(island->lock);
    /* walk */
    Mem_Unlock(island->lock);
```

DYNAMIC usa el lock global del managed heap (ya existe).

### 9. Internal Island: universo separado para ramcast

Actualmente el debug companion aloca su hash table (65536 buckets) en managed heap vía `malloc`. Para eliminar esa dependencia y tener todo autónomo, `Mem_Init` reserva una **Internal Island** de **1MB** en una región de memoria separada del pool de usuario:

```c
#define RAMCAST_INTERNAL_SIZE RAMCAST_MB(1)

/* En Mem_Init: */
ramcast_pool = platform_mem_reserve(user_total + stack_margin);
ramcast_internal = platform_mem_reserve(RAMCAST_INTERNAL_SIZE);
```

En Linux → `mmap` aparte. En Dreamcast → `sbrk` aparte o región fija.

**Por qué separada del pool de usuario:**
- Si el pool del usuario se corrompe, no arrastra al debug state
- No reduce el espacio disponible para islas de usuario
- Puedes dumpear/inspeccionar cada universo independientemente
- El debug companion puede seguir funcionando aunque el pool de usuario esté corrupto

**Usos de la Internal Island:**

| Componente | Tamaño aprox | Descripción |
|---|---|---|
| Hash table del tracker | ~524KB | 65536 buckets × 8 bytes (puntero 64-bit) |
| Nodos del tracker | ~200KB | ~8000 allocs activos × ~24 bytes |
| Headers de buffers DYNAMIC | ~64KB | ~200 headers × ~96 bytes |
| Debug state | ~16KB | Log buffers, callbacks, flags |
| Stats acumulados | ~4KB | Contadores de alloc/free por tag |
| Cadenas internas | ~32KB | Nombres duplicados para debug |
| Reserva | ~160KB | Para crecimiento futuro

**Beneficios:**
- Debug companion no depende de managed heap ni de `malloc` externo
- Todo ramcast vive en su propia memoria reservada
- La Internal Island es invisible al usuario (no aparece en `Mem_DumpMap`, no iterable)

**Implementación:**
```c
/* core.c */
static uint8_t *ramcast_internal_base;
static size_t   ramcast_internal_used;  /* bump pointer interno */

void *ramcast_internal_alloc(size_t size, size_t align) {
    void *ptr = ALIGN_PTR(ramcast_internal_base + ramcast_internal_used, align);
    ramcast_internal_used = ALIGN_UP(ramcast_internal_used + size, align);
    return ptr;
}
```

### 10. Mem_DebugSnapshot: core dump de ramcast

Además de los mensajes en stderr, el debug companion puede volcar el **estado completo de ramcast** a un archivo binario para inspección offline:

```c
void Mem_DebugSnapshot(const char *path);
```

**Contenido del snapshot:**

| Sección | Contenido |
|---|---|
| **Header** | Magic `"RCMP"`, versión, timestamp, tamaño total |
| **Pool de usuario** | Raw bytes del pool (`ramcast_pool`, `ramcast_pool_total`) |
| **Internal Island** | Raw bytes de la internal island + bump pointer |
| **Islands** | Chain completa: nombre, base, size, used, epoch, guards OK?, fallback, strategy, type |
| **Buffers** | Por cada island: chain de buffers (nombre, offset, size, capacity, epoch, flags) |
| **Managed heap** | Free list, bloques activos, stats de alloc/free |
| **Tracker** | Allocs activos (ptr, size, tag, file:line) |
| **Log** | Últimos N mensajes del log circular |
| **Canary report** | Resumen de canarios OK/corruptos por buffer y block |

**Formato de archivo** (propuesta inicial):

```
[HEADER: 32B]           magic + version + timestamp + total_size + section_count
[SECTION: 16B hdr + N bytes data]  type + offset + size
[SECTION: ...]
[SECTION: ...]
```

Cada sección es autocontenida (type + size + data). Esto permite:
- Inspeccionar con una tool aparte (`ramcast-inspect dump.rcdump`)
- Cargar solo las secciones que te interesan sin leer todo
- El formato es extensible (añadir secciones nuevas sin breaking change)

**Uso típico en PC (debug):**
```c
if (detect_corruption || signal_handler) {
    Mem_DebugSnapshot("crash_2026-07-29.rcdump");
    /* luego examinas offline: ramcast-inspect crash_2026-07-29.rcdump */
}
```

**Dreamcast:** pendiente. No hay filesystem y el serial es lento (~11KB/s). `Mem_DebugSnapshot` en DC se documenta como "no soportado" por ahora. En PC funciona completamente desde el día 1.

### 11. Política de errores

| Situación | Comportamiento |
|---|---|
| `Mem_BufferCreate(island, NULL, size, tag)` | **assert** (error de programación) |
| `Mem_BufferCreate(island, name, 0, tag)` | **assert** (tamaño 0 no tiene sentido) |
| `Mem_BufferCreate(island, name, size, tag)` isla locked | **assert** (debug) o **retorna NULL** (release) |
| `Mem_BufferCreate(island, name, size, tag)` sin espacio | **retorna NULL** (condición esperable) |
| `Mem_BufferCreateDynamic(NULL, 0, 0, tag)` | **assert** |
| `Mem_BufferCreateDynamic(name, 0, 0, tag)` | **assert** (tamaño 0) |
| `Mem_BufferResize(buf, 0)` | **retorna -1** (no permitido) |
| `Mem_BufferResize(buf, new)` excede `max_size` | **retorna -1** |
| `Mem_BufferResize(static_buf, x)` no es el último | **retorna -1** |
| `Mem_BufferDestroy(NULL)` | **assert** |
| `Mem_BufferDestroy(buf)` isla locked | **assert** (debug) o **retorna sin hacer nada** (release) |
| `Mem_BufferData(NULL)` | **assert** |
| `Mem_BufferFind(island, NULL)` | **assert** |
| Walk detecta header corrupto (magia/epoch inválida) | **retorna NULL** (walk termina) |
| Walk detecta puntero `next` fuera del island | **retorna NULL** (corrupción detectada) |
| `Mem_BufferLoad` pisa buffer siguiente (debug only) | **ramcast_debug_log warn + file:line** |

Regla general: error de programación → assert. Condición de runtime (OOM, full, corrupto) → return code / NULL.

### 12. Limitaciones conocidas

- **Free individual limitado en STATIC** — bump allocator no permite liberar buffers intermedios. `Mem_BufferDestroy` solo marca inválido (magia=0). **Excepción pop-last:** si es el último buffer, el bump retrocede y el espacio se recupera
- **Resize limitado en STATIC** — solo el último buffer del island puede crecer sin romper a sus vecinos. Intentar resize de un buffer intermedio falla (retorna -1)
- **Tabla inline no es O(1)** — enumerar buffers es O(n) walk. Con ~decenas de buffers no hay problema. Si fueran miles, considerar tabla separada (no prioridad ahora)
- **Debug snapshot** — `Mem_DebugSnapshot()` vuelca estado completo a archivo binario. Solo PC por ahora (Dreamcast pendiente)
- **Slab pool para buffers pequeños** — fuera del plan actual. Feature futuro: N slots de tamaño fijo, alloc/free O(1), sin overhead de header inline. Útil para partículas, comandos PVR, eventos
- **Buffers encadenados (scatter-gather)** — fuera del plan actual. Feature futuro: buffer lógico hecho de N chunks no-contiguos que crece automáticamente

## Mapa: qué va en librería base y qué en debug companion

Siguiendo el patrón weak/strong existente en ramcast, así se distribuye cada componente:

### Librería base (`libramcast_pc.a` / `libramcast_dc.a`) — siempre presente

| Componente | Archivo | ¿Por qué aquí? |
|---|---|---|
| `ramcast_buffer_s` struct + tipos | `internal/buffer.h`, `internal/types.h` | El tipo base necesario para compilar cualquier código que use buffers |
| `Mem_BufferCreate` / `CreateDynamic` | `src/buffer.c` | API pública nuclear — debe estar siempre disponible |
| `Mem_BufferDestroy` (incluyendo pop-last) | `src/buffer.c` | Gestión de ciclo de vida |
| Todos los accessors (`Data`, `Name`, `Size`, `Capacity`, `Tag`, `Type`, `Island`) | `src/buffer.c` | Operaciones básicas, sin side effects de debug |
| `Mem_BufferResize`, `Mem_BufferLoad`, `Mem_BufferZero`, `Mem_BufferFill` | `src/buffer.c` | Operaciones de datos — funcionalidad core |
| `Mem_BufferFirst`, `Next`, `Count`, `Find` (STATIC) | `src/buffer.c` | Navegación — necesaria incluso sin debug |
| `Mem_IslandLock`, `Mem_IslandUnlock` | `src/island.c` | Control de creación/destrucción en runtime |
| Incremento de epoch en `Mem_ClearIsland`/`Mem_EraseIsland`; `buffer_mode` | `src/island.c` | Consistencia del island, no es debug |
| Thread safety (locks en buffer ops) | `src/buffer.c` | Corrección, no debug |
| `ramcast_internal_alloc` + reserva de Internal Island | `src/core.c` | Infraestructura interna, debug companion la usa pero no depende de ella |
| Stubs débiles para hooks de buffer | `src/debug_stubs.c` | **Patrón weak**: sin debug companion, estos son no-ops |

### Debug companion (`libramcast_debug_pc.a` / `libramcast_debug_dc.a`) — solo al linkear

| Componente | Archivo | ¿Por qué aquí? |
|---|---|---|
| Canary set/verify en buffer create/destroy | `src/debug/canary.c` | Ya existe, solo añadir llamadas desde debug.c |
| Overlap detection en `Mem_BufferLoad` | `src/debug/debug.c` | Debug: verifica que write no pise el buffer siguiente, warn con file:line |
| Fill init (0xCD) en create, fill dead (0xFA) en destroy | `src/debug/debug.c` | Ya existe, solo añadir hooks |
| Tracker de alloc/free con file:line para buffers | `src/debug/track.c` | Feature de debug: leak detection con file:line exacto |
| `Mem_DumpBuffers` / `Mem_DumpAllBuffers` con logging completo | `src/debug/debug.c` | Dump de buffers STATIC solo, o STATIC + DYNAMIC |
| `Mem_DebugSnapshot` → archivo binario | `src/debug/snapshot.c` **(nuevo)** | Operación pesada, solo para debug |
| Hash table del tracker + headers DYNAMIC en Internal Island | `src/debug/track.c`, `src/buffer.c` | La lista global de DYNAMIC y tracker usan `ramcast_internal_alloc` |

### Regla visual

```
Sin debug companion:
  [app] → link → [libramcast_pc.a]
                   ├─ buffer.c  (todo: create, resize, walk, ...)
                   ├─ island.c  (epoch)
                   ├─ core.c    (internal island)
                   └─ debug_stubs.c (no-ops)

Con debug companion:
  [app] → link → [libramcast_debug_pc.a] → [libramcast_pc.a]
                   ├─ debug.c     (fill hooks)
                   ├─ canary.c    (canary hooks)
                   ├─ track.c     (tracker en internal island)
                   ├─ snapshot.c  (Mem_DebugSnapshot)
                   └─ sobreescribe stubs débiles de debug_stubs.c
```

## Archivos a modificar/crear

| Archivo | Acción | Propósito |
|---|---|---|
| `include/ramcast/internal/buffer.h` | **Crear** | Struct `ramcast_buffer_s`, macros, inline helpers |
| `include/ramcast/internal/types.h` | **Modificar** | Alias `ramcast_buffer_t`, typedef; añadir `epoch`, `buffer_mode`, `locked` a `ramcast_island_s` |
| `include/ramcast/memory.h` | **Modificar** | Declaraciones de API `Mem_Buffer*` |
| `include/ramcast/ramcast.h` | **Modificar** | Asegurar que buffer.h se incluye |
| `include/ramcast/ramcast_debug.h` | **Modificar** | Stubs de debug para buffers; declarar `Mem_DebugSnapshot` |
| `src/buffer.c` | **Crear** | Implementación principal |
| `src/debug_stubs.c` | **Modificar** | Stubs débiles para hooks de buffer |
| `src/debug/debug.c` | **Modificar** | Lifecycle hooks que operan sobre buffers |
| `src/core.c` | **Modificar** | Reservar Internal Island (1MB separado) en `Mem_Init`; función `ramcast_internal_alloc` |
| `src/island.c` | **Modificar** | Incrementar epoch en Clear/Erase; `buffer_mode` al crear primer buffer; `Mem_IslandLock`/`Unlock` |
| `src/debug/track.c` | **Modificar** | Usar `ramcast_internal_alloc` para hash table |
| `src/debug/snapshot.c` | **Crear** | `Mem_DebugSnapshot`: serializar estado completo a archivo |
| `Makefile` | **Modificar** | Añadir `src/buffer.o` a `OBJS` |
| `docs/API.md` | **Modificar** | Documentar nueva API |
| `examples/demo.c` | **Modificar** | Ejemplo de uso de buffers |
| `tests/test_buffers.c` | **Crear** | Tests unitarios de buffer API |

## Build

```makefile
# Makefile (línea ~156, junto a OBJS)
OBJS = ... src/buffer.o ...
```

Todos los targets (pc, dc, debug_pc, debug_dc) compilan buffer.c automáticamente.

## Tests

Nuevo test multiplataforma: `tests/test_buffers.c`

Casos a cubrir:
1. `Mem_BufferCreate` + `Mem_BufferData` + `Mem_BufferSize` + `Mem_BufferName` + `Mem_BufferTag`
2. `Mem_BufferLoad` + verificar datos
3. `Mem_BufferZero` + verificar ceros
4. `Mem_BufferFind` por nombre
5. `Mem_BufferFirst`/`Mem_BufferNext` iteración
6. `Mem_BufferCount`
7. `Mem_BufferDestroy` + verificar que se marca inválido
8. Pop-last: destruir último buffer retrocede bump pointer y `buffer_mode = 0`
9. Pop-last: destruir buffer del medio no retrocede bump
10. Resize del último buffer (STATIC)
11. Resize de buffer intermedio (debe fallar)
12. `Mem_BufferCreateDynamic` + resize + destroy
13. `Mem_DumpAllBuffers` lista STATIC + DYNAMIC correctamente
14. `Mem_IslandLock` bloquea Create/Destroy; `Mem_IslandUnlock` los permite
15. `Mem_ClearIsland` invalida todos los buffers (epoch)
16. Walk seguro ante corrupción de header (rango + magia)
17. `Mem_DebugSnapshot` genera archivo válido y se pueden leer secciones
18. Tag se preserva y se lee correctamente

## Orden de implementación sugerido

1. Internal Island: `core.c` — `ramcast_internal_alloc`, reserva de 1MB separado en `Mem_Init`
2. Structs y tipos (`buffer.h`, `types.h`) — struct buffer, epoch/buffer_mode/locked en island
3. `Mem_BufferCreate` (STATIC, bump inline, tag). Activa `buffer_mode` en primer buffer
4. `Mem_BufferData`, `Mem_BufferName`, `Mem_BufferSize`, `Mem_BufferCapacity`, `Mem_BufferTag`, `Mem_BufferType`
5. `Mem_BufferLoad`, `Mem_BufferZero`, `Mem_BufferFill`
6. `Mem_BufferFirst`, `Mem_BufferNext`, `Mem_BufferCount`, `Mem_BufferFind`
7. Epoch: incrementar en `Mem_ClearIsland`/`Mem_EraseIsland`; validar en walk
8. `Mem_BufferDestroy` — marcar inválido + pop-last + `buffer_mode=0` si vacío
9. Thread safety: locks en todas las operaciones de buffer
10. `Mem_IslandLock` / `Mem_IslandUnlock` — control de Create/Destroy
11. `Mem_BufferCreateDynamic` (managed heap, header en Internal Island, lista global)
12. `Mem_BufferResize`
13. Hooks de debug (stubs + debug companion): overlap detection en Load, fill, canary, tracker
14. Migrar tracker hash table + headers DYNAMIC a Internal Island
15. `Mem_DumpBuffers` + `Mem_DumpAllBuffers`
16. `Mem_DebugSnapshot` (PC only)
17. Tests
18. Documentación
19. Demo

## Preguntas abiertas / decisiones pendientes

- [ ] ¿Canario por defecto en todos los buffers, o solo cuando debug companion está linkeado? → **Propuesta: solo con debug companion**
- [ ] ¿`Mem_BufferLoadFile` lo hacemos ahora o después? → **Propuesta: después, no es crítico**
- [ ] ¿El header inline debe incluir `file:line` del create para debug? → **Propuesta: solo si debug companion linkeado, usando Internal Island**
- [ ] ¿`max_size=0` en DYNAMIC permite crecimiento ilimitado o desactiva dynamic? → **Propuesta: 0 = sin límite**
- [ ] ¿Alias `RC_Buffer*` además de `Mem_Buffer*`? → **Propuesta: sí, por consistencia**
