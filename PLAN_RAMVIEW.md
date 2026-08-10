# PLAN_RAMVIEW — Monitor remoto de memoria para ramcast

> Documento de plan. Se mantiene actualizado mientras se desarrolla la feature.
> Si se pierde contexto al hablar mucho, este archivo es la fuente de verdad.

## Propósito

Crear una **herramienta de escritorio externa** ("RAMView") que se conecta al
**debug companion** de una aplicación que usa ramcast y le muestra en tiempo
real su estado de memoria: uso, fragmentación, islas, leaks, eventos y
corrupción. También le permite **controlar** la instrumentación.

### Requisitos / restricciones

- **No altera la app instrumentada.** Solo necesita linkear `libramcast_debug`.
  El patrón weak/strong ya existente no cambia: el servidor IPC es *otra*
  implementación fuerte del debug companion.
- **Solo PC (Linux/x86_64) en v0.** El protocolo se diseña agnóstico de
  plataforma para que un futuro bridge de Dreamcast pueda hablar el mismo idioma.
- **Host libre**: es un binario separado, no parte de la librería.

## Decisiones acordadas

| Tema | Decisión |
|---|---|
| Transporte | **Socket Unix (af_unix)** + **TCP** (host puede llegar desde otra máquina) |
| Control | Sí — host puede disparar `SNAPSHOT`, `CHECK`, `LEAK_REPORT`, `SET_DBG_LEVEL` |
| Reporte de métricas | **Event-driven + throttling a 20 Hz** (no solo polling fijo) |
| UI host | **Dear ImGui** (backend SDL2/OpenGL), como **submódulo git** |
| Orden de implementación | 1) protocolo + lado app, 2) app de prueba, 3) host con UI |
| Formato de datos snapshot | Reutilizar el serializador de `Mem_DebugSnapshot()` |
| App de prueba | `test-ramcast-client`: app mínima que genera carga de memoria |

## Arquitectura

### Direcciones de mensajes

```
        ┌─────────────┐   socket (af_unix/TCP)   ┌──────────────────────┐
        │   RAMView   │ ◄──────────────────────► │  App (ramcast-debug) │
        │  (ImGui UI) │   request / response      │  ipc.c (server)      │
        └─────────────┘   + event stream          └──────────────────────┘
```

### Mensajes host → app (control)

| Mensaje | Descripción |
|---|---|
| `PING` | Handshake / keep-alive |
| `SUBSCRIBE` | Activar stream de eventos + interval de métricas |
| `GET_METRICS` | Snapshot puntual de métricas |
| `SNAPSHOT` | Pedir core dump (`Mem_DebugSnapshot`) |
| `CHECK` | Ejecutar `Mem_DebugCheck` y reportar resultado |
| `LEAK_REPORT` | Ejecutar `Mem_DebugLeakReport` |
| `SET_DBG_LEVEL` | Ajustar nivel/flags de debug en runtime |

### Mensajes app → host (datos / eventos)

| Mensaje | Descripción |
|---|---|
| `PONG` | Respuesta a PING + info de versión/protocolo |
| `METRICS` | Muestreo: uso, fragmentación, nº islas, nº allocs, etc. |
| `SNAPSHOT_DATA` | Datos binarios del snapshot |
| `CHECK_RESULT` | OK / corrupción detectada (con detalles) |
| `LEAK_DATA` | Lista de leaks con `file:line` |
| `EVENT` | Evento: `alloc`, `free`, `leak`, `canary_corrupt`, `guard_corrupt`, `panic` |

### Throttling de eventos / métricas

- El servidor **solo emite** `METRICS` y `EVENT` cuando **hay cambios**.
- Se limita la frecuencia a **20 Hz máx** por tipo (para no saturar el socket ni
  distorsionar las métricas por el "efecto observador").
- La app no hace polling del OS: el servidor se despierta por su propia actividad
  de alloc/free y por un timer de 50 ms (dedupe de cambios).

## Concurrencia

- Modelo por defecto: **thread de ramcast** que corre el servidor de socket.
- Alternativa opcional **sin-thread**: `rc_dbg_ipc_poll()` que la app llama en su
  main loop. La app elige; por defecto usa `Mem_DebugServerStart()`.
- El lock recursivo existente protege las llamadas a API pública del debug.

## Protocolo

- Binario, **versionado** (campo `protocol_ver` en PING/PONG).
- Encabezado de mensaje: `[magic][len][type][seq]` + payload.
- Serializable y agnóstico de plataforma (mismo `ipc_proto.h` sirve para un
  bridge DC futuro).

## Estructura de archivos a crear

```
include/ramcast/internal/ipc_proto.h   → protocolo compartido (enums, header, agnóstico)
include/ramcast/ramcast_debug.h        → + Mem_DebugServerStart/Stop, Mem_DebugServerSetPort
src/debug_stubs.c                      → + stubs débiles de hooks IPC
src/debug/ipc.c                        → servidor socket + enrutador de comandos (fuerte)
tools/ramview/                         → host desktop (ImGui + SDL2/OpenGL)
tests/test_ramcast_client.c            → app mínima de prueba (adicional 1)
Makefile                               → targets debug_ipc_pc, ramview, test_client
```

### Stubs débiles nuevos (patrón weak/strong)

| Stub | Propósito |
|---|---|
| `ramcast_debug_ipc_start(params)` | Arrancar servidor IPC |
| `ramcast_debug_ipc_stop()` | Detener servidor |
| `ramcast_debug_ipc_notify(category)` | Notificar cambio (dedupe + throttle) |
| `ramcast_debug_ipc_send_metrics()` | Emitir `METRICS` |
| `ramcast_debug_ipc_poll()` | Poll without-thread (opcional) |

## UI del host (RAMView)

Ventanas en Dear ImGui:
- **Overview**: uso total, allocaciones activas, fragmentación, gráfico en el tiempo.
- **Islands**: mapa de islas (tamaño, usadas, buffers).
- **Leaks**: tabla con `file:line` desde `LEAK_DATA`.
- **Logs / Eventos**: stream de `EVENT` con colores por severidad.
- **Control**: botones PING/CHECK/PING, selector de nivel de debug, botón SNAPSHOT.

Dependencias: **Dear ImGui como submódulo** (`https://github.com/ocornut/imgui`)
+ SDL2/OpenGL (backend). SDL se documenta como dependencia del sistema para el
host; imgui va vendored para no romper el build offline.

## Test de integración

`test-ramcast-client`:
1. Inicializa ramcast con debug companion.
2. Arranca el servidor IPC en un puerto conocido.
3. Genera carga: allocs libres, una isla fuga intencional, corrupción opcional.
4. El host (o un test script) se conecta, hace `CHECK`/`LEAK_REPORT`/`SNAPSHOT`
   y verifica la respuesta.

## Build

- `make debug_ipc_pc` → librería base + debug companion **con IPC**.
- `make test_client` → compila `test-ramcast-client`.
- `make ramview` → compila el host desktop.
- Correcto uso del `--whole-archive` para que los fuertes sobreescriban débiles.

## Orden de implementación

1. **Protocolo** (`ipc_proto.h`) — fundacional.
2. **Lado app**: stubs + servidor socket + enrutador + throttling.
3. **Build**: targets Makefile.
4. **App de prueba**: `test-ramcast-client`.
5. **Test de integración** app↔cliente.
6. **Submódulo imgui** + host RAMView (UI).
7. **Documentación**: `docs/API.md`, `AGENTS.md`.

## Estado

- [x] 1. Protocolo (`include/ramcast/internal/ipc_proto.h`)
- [x] 2. Lado app (server IPC `src/debug/ipc.c`, hilo + poll)
- [x] 3. Build targets (`test_client`, `test_ipc_pc`)
- [x] 4. test-ramcast-client
- [x] 5. Test de integración (`test_ipc_pc` verde)
- [x] 6. imgui submódulo + host (CLI `ramview_cli` + GUI `ramview_gui`)
- [x] 7. Documentación (API.md, AGENTS.md, README)
- [x] 8. `RESP_LEAK` tipado con `file:line` (servidor + CLI + GUI)
- [x] 9. Refinado `bytes_used` (suma de uso real de islas; free = total - used)

## Limitaciones conocidas (v0)

- `SNAPSHOT` devuelve ACK; el cuerpo completo (RESP_SNAPSHOT / secciones) es
  trabajo pendiente como en `Mem_DebugSnapshot`.
- Algunas fugas (p.ej. data de buffers de islands) no llevan `file` del caller,
  por lo que la GUI muestra `?` en la columna archivo.
- `bytes_free` aún solo refleja la free-list del managed heap (no contabiliza
  el resto del pool libre).
- GUI requiere SDL2 en el host (`libsdl2-dev`); GLFW no es necesario.

---

# Fase 2 — Árbol de memoria jerárquico con nombre (MemTree)

> Objetivo: **medir todo** con memoria nombrada y desglosable de forma jerárquica,
> como los pools de Quake. Ejemplo objetivo de vista:

```
global island: $used / $cap / $free
-- bsp: $used
   -- leafs: $X
   -- faces: $Y
   -- lightmap: $Z
   -- (resto sin nombre): $W
-- models: $A
   -- md2: $B
      -- (resto sin nombre): ...
-- (resto sin nombre en hunk): ...
zone island: $used / $cap / $free
hunk island: ...
```

## Decisiones acordadas (con el autor)

1. **Modelo**: árbol jerárquico de regiones por **contención de rangos**. Un nodo
   padre es un rango que contiene a sus hijos (encaja con pools anidados de Quake).
2. **API sí**: se añade una API de "regiones con nombre" al núcleo (Opción B).
3. **Transporte**: el árbol se envía **bajo demanda** (`GET_TREE`); aparte, un
   stream de **nodos sucios** a 20 Hz (bajo `SUBSCRIBE`) para refresh incremental.
4. **Naming opcional**: `Mem_Alloc`/`Mem_IslandAlloc` no cambian (no se exige
   nombre). Lo que no se nombra cae en un nodo `(resto sin nombre)` del padre,
   garantizando **conservación**: `used = Σhijos + resto + free`. Nada se pierde.
5. **UI "show 0-size memory"**: el host oculta por defecto los nodos de tamaño 0
   (incluye restos vacíos), con una checkbox para mostrarlos. El filtro es solo
   de presentación; el protocolo siempre entrega el árbol completo.

## Gap actual del núcleo (revisado)

| Nivel | Existe | Con nombre |
|---|---|---|
| Island | sí | sí (`char name[32]`) |
| Buffer | sí | sí (`Mem_BufferCreate`) |
| Sub-buffer / región anidada | **no** | — |
| Alloc managed (`Mem_AllocTagged`) | sí | **no** (solo tag) |
| Alloc de island (`Mem_IslandAlloc`) | sí | **no** |

## 1. Protocolo (`include/ramcast/internal/ipc_proto.h`)

- `RC_IPC_REQ_GET_TREE` (host, bajo demanda) → `RC_IPC_RESP_TREE` (app): array
  plano de nodos:
  ```c
  typedef struct RC_IPC_PACKED ramcast_ipc_node_s {
      uint32_t id, parent_id, kind;         /* kind: ISLAND|BUFFER|REGION|UNNAMED */
      uint64_t used, cap, free;             /* bytes por nodo */
      uint64_t addr_lo, addr_hi;            /* rango (contención) */
      uint32_t tag;
      uint32_t name_off;                    /* offset del string en blob tail */
      uint32_t reserved[4];
  } ramcast_ipc_node_t;
  ```
- `kind`: `RC_IPC_NODE_ISLAND = 0 | BUFFER = 1 | REGION = 2 | UNNAMED_REMAINDER = 3`.
- Mensaje incremental: `RC_IPC_RESP_NODE_DIRTY` (lista de ids sucios, ≤ 20 Hz).
- Blob tail de strings (mismo patrón que `RESP_LEAK`); límites `RC_IPC_TREE_MAXNODES`,
  `RC_IPC_TREE_STRPOOL` compartidos en el protocolo.

## 2. API de regiones (núcleo)

- `ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name,
  uint8_t *base, size_t size)` (+ `Mem_RegionDestroy`, `Mem_RegionClear`).
- **Islands y buffers se auto-registran** como regiones raíz/rama.
- Regiones se almacenan en el **Internal Island** (como el tracker).
- **Opt-out**: apps que no la usen → zero cargo, todo cae en `(resto sin nombre)`.
- Naming **opcional**: nada cambia en `Mem_Alloc*`.
- Backward-compat: alias `RC_Region*` + `mem_region_t` si hace falta.
- La contención es estricta: una región debe caber en la de su padre; los rangos
  no cubiertos por una región nombrada se reportan como `UNNAMED_REMAINDER` del padre.

## 3. Servidor (`src/debug/ipc.c`)

- Handler `GET_TREE`: recorre islands → buffers → regiones; calcula
  `used/cap/free/resto` por nodo (resto = cap − Σchildren.used − free, clamp ≥ 0).
- Registro de "nodos sucios" en alloc/free para el stream incremental.

## 4. Host

- **GUI**: panel `MemTree` con `ImGui::TreeNode`; columnas `$used/$cap/$free/resto`,
  colores por `kind`, refresh por botón + dirty-stream, y **checkbox
  "show 0-size memory"** (default: ocultos los nodos de tamaño 0).
- **CLI**: opción `--tree` que imprime el árbol en texto con la misma lógica.

## 5. Tests y docs

- `test_ipc`: valida `GET_TREE` (raíces = islands, buffer nombrado presente,
  `resto ≥ 0`, se cumple la conservación).
- Actualizar `docs/API.md`, `AGENTS.md`, `PLAN_RAMVIEW.md`, `README.md`.

## Orden de ejecución (Fase 2)

1. Protocolo `ipc_proto.h` (estructuras + enums + límites).
2. API de regiones en el núcleo (`src/region.c` nuevo + header).
3. Server IPC: `GET_TREE` + nodos sucios.
4. Host: panel MemTree (GUI) + `--tree` (CLI).
5. Tests + docs.

## Pendiente de decidir / puede variar

- ID asignación (ids estables por nodo o por recorrido) — se fija en el protocolo v2.
- Si `UNNAMED_REMAINDER` se omite cuando `used == 0` en el protocolo o solo en la UI.

---

# CHECKPOINT — Notas de implementación (sobrevive a compactación de contexto)

> Estado del código y convenciones para retomar sin perder el detalle.
> Fecha checkpoint: 2026-08-09. Commit base: `a12f14e Add RAMView remote monitoring over IPC debug server`.

## Estado de archivos ya existentes (v1)

- **`include/ramcast/internal/ipc_proto.h`** — protocolo binario. `RC_IPC_MAGIC`=`0x52434159`,
  `RC_IPC_PROTO_VERSION=1`, `RC_IPC_HEADER_SIZE=17` (`[magic u32][ver u16][flags u16][len u32][type u8][seq u32]`).
  `RC_IPC_PACKED = __attribute__((packed))`. `RC_IPC_FLAG_REQUEST=0x0001` (bit dirección).
  Mensajes requests: `PING=0,SUBSCRIBE=1,GET_METRICS=2,SNAPSHOT=3,CHECK=4,LEAK_REPORT=5,SET_DBG_LEVEL=6,QUIT=7`.
  Mensajes resp/event: `PONG=128,METRICS=129,SNAPSHOT=130,CHECK=131,LEAK=132,EVENT=133,ERROR=134,ACK=135`.
  Errores: `RC_IPC_ERR_NONE..TOO_BIG=0..6`. `RC_IPC_LEAK_MAX=192`, `RC_IPC_LEAK_STRPOOL=4096`.
  **Para FASE 2 añadir:** `RC_IPC_REQ_GET_TREE=8`, `RC_IPC_RESP_TREE=136`, `RC_IPC_RESP_NODE_DIRTY=137`,
  `ramcast_ipc_node_t` (packed), enums `RC_IPC_NODE_ISLAND=0,BUFFER=1,REGION=2,UNNAMED_REMAINDER=3`,
  límites `RC_IPC_TREE_MAXNODES=512`, `RC_IPC_TREE_STRPOOL=16384`.
- **`src/debug/ipc.c`** — servidor. `g_srv` (listener=-1, client=-1, subscribed, dirty, seq_msg, seq_event).
  `ipc_send_msg/recv_hdr/recv_payload(noinline)/service_client/collect_metrics/send_metrics/send_leak_report`.
  Hilo: `ipc_thread_main` acepta 1 cliente, `O_NONBLOCK`, `usleep(1000)`. API: `Mem_DebugServerStartUnix(path)`,
  `Mem_DebugServerStartTcp(port)`, `Mem_DebugServerStop`, `Mem_DebugServerPoll`. Hooks fuertes:
  `ramcast_debug_ipc_notify(category)` (marco dirty), `ramcast_debug_ipc_event(...)` (push evento con blob file).
- **`include/ramcast/ramcast_debug.h`** — API pública debug. `Mem_SetDebugLevel/Output/File/Callback`,
  `Mem_DebugCheck/LeakReport/CanaryReport/CrashDump/Snapshot`, IPC: `Mem_DebugServerStartUnix/Tcp/Stop/Poll`.
  Stubs wire weak: `ramcast_debug_ipc_notify`, `ramcast_debug_ipc_event`.
- **`src/debug_stubs.c`** — todos los hooks debug como `__attribute__((weak))` no-ops.
- **`src/debug/track.c`** — tracker. `debug_tracker->slots[bucket]`, `alloc_counter`, `entry_count`.
  `debug_tracker_add/remove/dump`. `ramcast_debug_track_alloc` llama `ramcast_debug_ipc_event(RC_IPC_EV_ALLOC,...)`.
- **`tools/ramview/ramview_client.h`** — host client: `rv_connect(path)`, `rv_send(fd,type,payload,len)`,
  `rv_recv_type(fd,want,out,max)` (itera hasta type deseado). Incluye `ramcast/internal/ipc_proto.h`.
- **`tools/ramview/ramview_cli.c`** — consola: PING/METRICS/CHECK/LEAK(estructurado). Flags `--check`, `--leak`.
- **`tools/ramview/ramview_gui.cpp`** — ImGui+SDL2+OpenGL3. Funciones: `rv_poll(Stats&)`,
  `draw_overview`, `draw_control`, `draw_leaks` (+ `LeaksState g_leaks`, `rv_fetch_leaks`). API ImGui usada:
  `ImGui_ImplSDL2_InitForOpenGL`, `ImGui_ImplOpenGL3_Init("#version 150")`, backends `imgui_impl_sdl2.cpp` +
  `imgui_impl_opengl3.cpp`. glViewport usa `SDL_GL_GetDrawableSize`. ImGui v1.93 WIP (submódulo).
- **Tests:** `tests/test_ipc.c` (integración in-process, PASS), `tests/test_ramcast_client.c` (app de prueba,
  fugas intencionales). `scripts/run_ramview_demo.sh` (CLI/GUI en un comando). Makefile targets:
  `debug_pc`, `test_client`, `test_ipc_pc`, `ramview_cli`, `ramview_gui` (GUI requiere `libsdl2-dev`).

## Convenciones de código (obligatorias para Fase 2)

- Naming: `ramcast_*_s` (structs), `ramcast_*_t` (types), API `Mem_*`, aliases `RC_*`/`mem_*` legacy.
- 32-byte align: `RAMCAST_ALIGNAS_SIZE(32)`. Branch pred: `RAMCAST_LIKELY/UNLIKELY`.
- `#include <ramcast.h>` es el único include público; internals vía `ramcast/internal/`.
- Payloads IPC con u64 deben ir `RC_IPC_PACKED`. Strings en **blob tail** con `*_off` u32 (sin punteros).
- Host convive con el protocolo: NO añadir campos en mitad de structs versionados sin subir `RC_IPC_PROTO_VERSION`.
- El debug companion se linkea con `--whole-archive` ANTES de la base (strong sobreescribe weak).

## Núcleo: API de regiones (Fase 2, trabajo nuevo)

- **Archivo nuevo** `src/region.c` + `include/ramcast/memory.h` declara públicas.
- Datos en el **Internal Island**: `ramcast_internal_alloc(size, 32)` (como tracker/buffers DYNAMIC headers).
- Estructura interna (sugerida):
  ```c
  typedef enum { RC_REGION_ISLAND, RC_REGION_BUFFER, RC_REGION_USER } ramcast_region_kind_t;
  struct ramcast_region_s {
      char name[32]; uint8_t *base; size_t size; size_t used;
      int tag; uint32_t kind; uint32_t epoch;
      struct ramcast_region_s *parent, *first_child, *next_sibling;
      uint32_t magic; /* RC_REGION_MAGIC */
  } RAMCAST_ALIGNAS_SIZE(32);
  ```
- **Auto-registro**: al `Mem_CreateIsland` → región raíz (kind ISLAND). al `Mem_BufferCreate` → región
  hija del island (kind BUFFER). `Mem_RegionCreate` basado en otro region → hijo por contención de rango.
- `used` de un region: para BUFFER = `Mem_BufferSize`; para ISLAND = `isl->used`; para resto = tracking propio
  si la app incrementa con `Mem_RegionCommit`/`Mem_RegionAlloc` (opcional, puede calcularse por contenedor).
- **Conservación** en el server: `resto = cap(parent) - Σ(children.used) - free(parent)` clamp ≥ 0.

## Orden de implementación Fase 2 (marcar con [x] al terminar)

1. [x] Protocolo: `ipc_proto.h` (`GET_TREE`, `RESP_TREE`, `NODE_DIRTY`, `ramcast_ipc_node_t`, enums, límites).
2. [x] API regiones núcleo: `src/region.c`, auto-registro en island.c/buffer.c, declarar en memory.h.
3. [x] Server `ipc.c`: handler `GET_TREE` (recorrer árbol, calcular used/cap/free/resto, serializar) + nodos sucios.
4. [x] Host `ramview_gui.cpp`: panel `MemTree` (ImGui TreeNode, columnas, checkbox "show 0-size memory", refresh + dirty-stream).
   `ramview_cli.c`: flag `--tree` (imprime árbol texto).
5. [x] `tests/test_ipc.c`: assert GET_TREE (raíces=islands, buffer presente, resto≥0, conservación).
6. [x] Docs: API.md, AGENTS.md, README, PLAN_RAMVIEW (marcar estado).

## Estado de ejecución (2026-08-09)

Implementado y verificado en PC: protocolo, API de regiones `Mem_Region*`, servidor
`GET_TREE`, clientes (CLI `--tree` y GUI panel `MemTree` con `show 0-size memory`),
y asserts de conservación en `test_ipc` (`make test_ipc_pc` verde).
`RESP_NODE_DIRTY` (stream incremental de ids sucios) quedó definido en el protocolo
pero el servidor aún no emite nodos sucios; el host refresca el árbol bajo demanda.
Vista de ejemplo verificada: `ramview_cli --tree` muestra island→buffer→región→resto
con used/cap/free y conservación (used = Σ hijos + resto).

> **Nota posterior:** el párrafo de arriba quedó desactualizado al implementar los
> 4 pendientes (ver sección "✅ Resuelto"): el servidor SÍ emite `RESP_NODE_DIRTY`
> + `RESP_TREE` a 2 Hz bajo `SUBSCRIBE`, y la GUI tiene auto-refresh.
> Además se corrigió un crash de ImGui en la GUI: `draw_tree()` envolvía el árbol
> en `BeginTable`/`EndTable`, mezclando el ID stack de los `TreeNodes` con el de la
> tabla → "Mismatching PushID/PopID!". Se quitó la tabla y el árbol se renderiza
> directo en la ventana. `test_ramcast_client` ahora crea regiones (con una anidada
> `subpart`→`leafpart`) para que el demo muestre la jerarquía completa.
> Verificado: GUI corre sin abortar; `ramview_cli --tree` muestra isl→buf→reg→reg→resto.

## Alcance y alcance pendiente

> **IPC / RAMView = solo PC (Linux host).** Dreamcast aún tiene mucho que pulir y
> no es objetivo ahora; el IPC no se usa activo en DC en este momento. `region.c`
> vive en la lib común (compila para DC) pero no hay test DC ni intención de usarlo
> todavía en hardware. Todo el trabajo pendiente de abajo es PC.

### Mejoras pendientes de la Fase 2 (registro para no perderlas)

1. **Stream incremental en vivo** — `RESP_NODE_DIRTY` definido en el protocolo pero
   el servidor NO emite nodos sucios hoy (falta registrar dirty en alloc/free y
   emission throttleada ~2 Hz, más lenta que métricas por el tamaño). El panel
   MemTree solo refresca al pulsar el botón; no hay auto-refresh del árbol como sí
   lo hay para métricas (`auto_refresh`).
2. **Concurrencia del árbol** — `ipc_send_tree` recorre `ramcast_island_head`,
   buffers y `ramcast_region_head` sin lock en el hilo IPC mientras la app aloja/
   libera: carrera de datos latente. Decidir GET_TREE bajo la mutex del debug
   (bloqueo corto) o snapshot. Misma clase de problema que el hang con managed heap
   anotado en "Riesgos" (este solo está pendiente de decisión, no de test).
3. **Anidación región→región** — el modelo es "contención de rangos" (soporta pools
   anidados), pero el serializador atribuye cada región solo al island o al buffer,
   no a otra región. Un sub-buffer dentro de otro no anida como hijo de región.
4. **`Mem_RegionCommit` solo crece `used`** — no permite decrementar o resetear el
   uso sin destruir la región.
5. **Pulido del panel GUI** — los `(resto sin nombre)` no usan color diferenciado
   por `kind` (el plan original mencionaba "colores por kind").

### ✅ Resuelto (2026-08-09, complementario)

Todo lo de arriba quedó implementado:

1. **Stream en vivo** — `ramcast_debug_ipc_notify` marca `tree_dirty`; el push del
   servidor (bajo `SUBSCRIBE`) emite `RESP_NODE_DIRTY` + `RESP_TREE` a 2 Hz
   (`IPC_TREE_MIN_INTERVAL_MS=500`). El panel GUI añade **auto-refresh** del árbol
   (checkbox, cada 500 ms) con `rv_fetch_tree()`.
2. **Concurrencia** — `ipc_send_tree` toma la **mutex global recursiva**
   (`extern pthread_mutex_t managed_mutex`, la misma que protege alloc/free) al
   construir el árbol → instantánea consistente de islands/buffers/regiones.
3. **Anidación región→región** — contención estricta: `ipc_region_parent` elige el
   **menor contenedor** (island/buffer/región) que cubre por completo el rango;
   `ipc_tree_emit_regions` emite recursivamente padre→hijos. Verificado en
   `test_ipc` con una región "leafpart" anidada en "subpart".
4. **`Mem_RegionReset(region)`** — nueva API pública (used=0 sin destruir).
   Commit sigue creciendo `used`; reset lo devuelve a 0.
5. **Color por kind en GUI** — isl=verde, buf=cian, region=amarillo, resto=gris;
   prefijos `[isl]/[buf]/[reg]/[res]` en el label del nodo.

### Orden recomendado para cerrar estos pendientes (PC)

1. Auto-refresh del árbol en la GUI + stream `NODE_DIRTY` (cierra "verlo en vivo").
2. Lock/snapshot para `GET_TREE` (robustez, evita la carrera).
3. Anidación región→región por contención (recursión en la serialización).
4. Decremento/reset en `Mem_RegionCommit` + color por `kind` en el panel.

## Riesgos / cosas a no romper

- No romper `test_ipc_pc` (verde), `test_debug_pc`, `ramview_cli/gui` build limpio sin warnings.
- El hang descubierto: `Mem_AllocTagged` sobre `Mem_Init(NULL)` devuelve NULL (sin managed heap). Configurar
  `heap_size` para allocs managed; y `Mem_Check` puede colgarse con allocs managed vivos + servidor IPC — evitarlo
  en tests usando fugas de buffer de island.
- No tocar la lista libre del managed heap salvo para lecturas en `ipc_collect_metrics`.