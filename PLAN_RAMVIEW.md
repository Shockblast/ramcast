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