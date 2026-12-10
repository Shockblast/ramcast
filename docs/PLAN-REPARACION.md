# Plan de reparación de ramcast

Plan derivado de la revisión de diciembre de 2026. Objetivo: corregir los
bugs reproducidos en PC sin romper la API que usa Makroncast, por fases
verificables. Cada tarea lleva: archivos, cambio concreto y criterio de
aceptación (un test que hoy falla o no existe y debe pasar).

Principios:

- **No tocar el núcleo que funciona** (pool, SQ, islands) salvo en la Fase 1.
- **Test primero en PC**, y solo después validar en Flycast/hardware.
- Cada fase termina con `make test_pc && make test_debug_pc &&
  make test_wrap_pc && make demo_pc` en verde, más la corrida ASan/UBSan.
- Las reproducciones originales viven en `/tmp/opencode/repro*.c`; hay que
  portarlas como tests del repo antes de corregir (rojo → verde).

Tamaños: S = horas, M = 1-2 días, L = varios días.

---

## Fase 0 — Red de seguridad de tests (previa a todo) · S

Sin esto, cualquier fix puede regresar en silencio.

1. **Quitar el `while(1)` en Linux** de los tests (`tests/test_ramcast.c:100`,
   `test_islands.c`, `test_alignment.c`, `test_erase.c`, `test_stress.c`,
   `test_bench.c`, `test_sq_unaligned.c`, `test_stack_config.c`,
   `test_external_pressure.c`, `test_debug.c:220`): en `PLATFORM_LINUX`
   retornar el veredicto; reservar el spin para Dreamcast.
2. **Makefile:** que el timeout (124) solo sea PASS en binarios DC; en PC
   un 124 tras la Fase 0.1 ya no debería ocurrir, y si ocurre es FAIL.
3. **Añadir target `test_asan_pc`:** compila los tests con
   `-fsanitize=address,undefined -fno-sanitize-recover=all` enlazando las
   fuentes directamente (patrón ya probado manualmente: `src/core.c
   island.c managed.c stats.c audit.c buffer.c region.c debug_stubs.c
   platform/{dispatch.c,linux/*.c}`).
4. Portar las reproducciones como casos en los tests existentes:
   - `foreign_realloc` → `tests/test_ramcast.c`
   - `epoch`, `destroy_first`, `mix_islandalloc` → `tests/test_buffers.c`
   - bucle create/destroy dinámico → `tests/test_buffers.c`
   - canario de buffers → `tests/test_debug.c`

**Aceptación:** `make test_pc` termina sin timeouts en PC y los casos
nuevos fallan contra el código actual (rojo confirmado).

## Fase 1 — Seguridad crítica (bugs 1-5 de la revisión) · S/M

### FIX-01 (S) — `Mem_BlockSize`/`Mem_Realloc` no desreferencian punteros ajenos
- Archivos: `src/managed.c` (`Mem_Realloc:131`, `Mem_BlockSize:253`).
- Cambio: al inicio de ambas, `if (!Mem_IsManaged(ptr))` →
  `BlockSize` devuelve 0; `Realloc` escanea islands para el mensaje
  actual **sin** leer `ptr-32` (o directamente devuelve NULL).
  `Mem_Free` ya hace esto bien; reutilizar el patrón.
- Aceptación: `foreign_realloc` (puntero en página mmap sin 32B previos)
  no hace segfault; puntero de island sigue devolviendo `NULL`/0 con log.

### FIX-02 (S) — Los accessors de buffer respetan el epoch
- Archivos: `src/buffer.c` (accessors 108-155, también `Resize`,
  `Load`/`Zero`/`Fill` vía un helper común `buf_valid()`).
- Cambio: helper que exige `magic` **y**, para STATIC,
  `buf->epoch == buf->island->epoch` (con `island->magic` válido).
  Al invalidar, accessors devuelven NULL/0 y las ops no tocan memoria.
- Aceptación: tras `Mem_ClearIsland` (y antes de reusar el hueco),
  `Mem_BufferData(old) == NULL`. Nota: los handles son punteros crudos
  a memoria bump; una vez el hueco se reusa, el handle viejo y el
  nuevo son la misma dirección y no hay forma de distinguirlos sin
  cambiar la API a handles generacionales. El contrato documentado es
  no tocar handles tras un Clear (ver Fase 6).

### FIX-03 (M) — Canario de buffers fuera del payload del usuario
- Archivos: `src/buffer.c` (`Mem_BufferCreate:59-61`,
  `Mem_BufferCreateDynamic:101-103`, `Destroy:244,265`), posiblemente
  `src/debug/canary.c`.
- Cambio: reservar hueco — `capacity = ALIGN32(size + (canary?4:0))` en
  STATIC y `canary_set(data, capacity)`; en DYNAMIC **no** poner segundo
  canario: usar el del allocator, que ya reserva 4B y conoce el tamaño de
  bloque (verificar con el tamaño real de bloque, no con `size`).
  Alinear `FillDead`/`Track` al mismo criterio de tamaño en ambos tipos.
- Aceptación: test con companion enlazado: llenar el 100% del buffer con
  un patrón y `Mem_BufferDestroy` no aborta; un desbordamiento de 4B
  constructivo sí se detecta en `Mem_VerifyCanaries`/destroy.

### FIX-04 (S) — Tracker de debug: o funciona, o lo dice
- Archivos: `Makefile` (targets `debug_pc*`/`debug_dc`: forzar
  `RAMCAST_INTERNAL_KB=512` al compilarlos, o variable separada
  `DEBUG_INTERNAL_KB`), `src/debug/debug.c` (`Mem_DebugLeakReport`),
  `config.mk.example` (unificar el default documentado: 16 vs 32).
- Cambio: `Mem_DebugLeakReport` debe distinguir "tracker no inicializado"
  de "sin leaks". `ramcast_debug_lifecycle_init` no debe anunciar
  "enabled" si `debug_tracker_init` falló.
- Aceptación: `make test_debug_pc` ya no imprime `[FATAL] out of internal
  memory`; una fuga deliberada aparece en el reporte.

### FIX-05 (M) — Reciclaje de cabeceras DYNAMIC y regions
- Archivos: `src/buffer.c` (freelist `dynamic_free_head`, reutilizar en
  `Mem_BufferCreateDynamic`), `src/region.c` (freelist análoga en
  `Mem_RegionCreate`/`Destroy`), `src/core.c` (`ramcast_internal_alloc`
  sin cambios).
- Cambio: al destruir, enlazar el nodo en la freelist en vez de perderlo;
  al crear, consumir primero la freelist. El internal bump sigue siendo
  la fuente solo para nodos nuevos.
- Aceptación: bucle de 2000 create/destroy dinámicos (y de regions) sin
  agotar el Internal Island con el heap libre.

## Fase 2 — Navegación de buffers y contrato de islands · M

### FIX-06 (M) — Lista enlazada real para buffers STATIC
- Archivos: `include/ramcast/internal/types.h` (campo `buffer_head` en
  `ramcast_island_s`), `include/ramcast/internal/buffer.h`,
  `src/buffer.c` (`Create`, `Destroy`, `First`, `Next`, `Find`, `Count`).
- Cambio: enlazar cada STATIC por su campo `next` (hoy sin usar en STATIC)
  manteniendo orden de creación; `First` devuelve la cabeza,
  `Next` sigue `next`. Eliminar el escaneo por el payload (paso 32B).
  `Clear`/`Erase` ponen `buffer_head = NULL` (el epoch sigue invalidando
  handles sueltos). El pop-last físico se mantiene: solo si el buffer es
  el último físicamente se retrocede `used`.
- Aceptación: `destroy_first`, `destroy_middle_walk` y
  `mix_islandalloc` (island-alloc previo ya no rompe la enumeración) en
  verde; ningún acceso interpreta datos de usuario como cabeceras.

### FIX-07 (S) — Contrato explícito island↔buffer
- Archivos: `src/buffer.c`, `docs/API.md`.
- Cambio: decidir y documentar si se permite mezclar `Mem_IslandAlloc`
  con buffers en el mismo island (con FIX-06 funciona; documentarlo) o
  prohibirlo devolviendo NULL en `Mem_BufferCreate` si `used>0 &&
  !buffer_mode`. Incluir `Mem_BufferResize` en el respeto a `locked`
  (hoy solo Create/Destroy lo chequean) y en el chequeo de epoch.
- Aceptación: test de island bloqueado también bloquea Resize; la
  mezcla excluye el comportamiento ambiguo o está documentada+testeada.

### FIX-08 (S) — Regions: semántica coherente
- Archivos: `src/region.c`.
- Cambio: `Mem_RegionNext` debe filtrar por el mismo island que el
  `buf` actual (paridad con `Mem_RegionFirst`); renombrar/documentar que
  `used` es marca de agua alta (offset máximo confirmado), no suma de
  bytes; eliminar el cálculo `span` muerto.
- Aceptación: enumeración First/Next sobre dos islands entrelazados no
  mezcla regiones.

## Fase 3 — Estadísticas, cierre de huecos de API · S

### FIX-09 (S) — `Mem_GetStats` honesto
- Archivos: `src/stats.c`.
- Cambio: `total_used` = usado real + reservas de islands + overhead de
  floor/internal; `total_free` = `pool_total - floor_used` (lo que queda
  carvable), no `pool - used`. Añadir si hace falta
  `total_reserved`. Mientras tanto, corregir la etiqueta "Total Free".
- Aceptación: con un island de 8 MB usado al 1%, `total_free` no incluye
  esos 8 MB.

### FIX-10 (S) — Guardas de invariantes baratas
- `src/island.c`: `Mem_SetFallback` rechaza ciclos (auto-enlace y
  cadenas detectadas con límite de saltos ≤ nº islands);
  `Mem_DestroyIsland` rechaza destruir el island `System`
  (`strategy == MANAGED`) destruido con heap vivo.
- `src/managed.c`: `Mem_AllocTaggedInternal` no llamar a
  `Mem_GetStats` bajo lock sin necesidad (recopilar contadores en el
  propio escaneo) — elimina la dependencia del mutex recursivo ahí.
- `src/core.c`: init de mutex antes de cualquier lock en el path de
  auto-init (mover `platform_mutex_init` al primer uso con guarda
  propia, o documentar que el auto-init sin `Mem_Init` previo no está
  soportado en Linux y quitar la rama).
- Aceptación: tests de ciclo de fallback y de destroy-System devuelven
  error controlado, no crash ni recursión.

### FIX-11 (M) — `Mem_EraseTag` sin ventana de corrupción
- Archivos: `src/core.c:303-358`.
- Cambio: en la fase 3 (re-lock) revalidar además
  `b->size == sizes[i]` antes de wipe/free; si el batch se truncó,
  repetir por tandas hasta completar (hoy trunca en silencio con
  logging apagado) o devolver aviso siempre visible en debug.
  En islands, guardar `epoch` junto al puntero y revalidar.
- Aceptación: test de estrés con hilos en Linux (otra hebra asignando
  con el mismo tag durante el wipe) sin corrupción detectada por
  `Mem_Check` posterior. En DC el riesgo es ISR; dejar constancia en
  comentario y no asignar desde ISR documentado en API.md.

## Fase 4 — Companion de debug: que detecte lo que promete · M

### FIX-12 (M) — Tests de debug con dientes
- Archivos: `tests/test_debug.c`.
- Cambio: el test de canario debe desbordar de verdad y asertar
  detección; el de leaks debe crear una fuga deliberada y asertar que
  aparece (y que tras liberarla no aparece); el de fill debe leer el
  patrón 0xCD/0xFA; quitar asserts tautológicos (`size_t >= 0`).
- Aceptación: si se rompe el canario/tracker a propósito, el test cae.

### FIX-13 (S) — Puesta en orden del companion
- `ramcast_debug_guard_verify` debe devolver el resultado real (hoy
  siempre 1) y sus callers tratarlo, o quedar como log-only renombrado.
- `ramcast_debug_lifecycle_shutdown`: llamar desde un único sitio
  (atexit en Linux; en DC, función pública documentada que Makroncast
  invoque al salir). Sin cambios de comportamiento silenciosos.
- `debug_log_write`: clamp de `off` tras `vsnprintf` **antes** de
  añadir `[file:line]`.
- `ramcast_format_size`: versión sin floats (skip "%.2f" con división
  entera) para paths DC, o advertencia explícita de que `Mem_Stats` en
  DC no debe ser el primer uso de float del programa; evaluar usarla
  siempre para no depender del orden de llamadas de la app.
- Aceptación: shutdown imprime el dump de leaks en un programa PC de
  juguete que fuga a propósito; build DC pasa `-Wall` sin el abort()
  implícito (incluir `<stdlib.h>` donde se use `RAMCAST_ERROR`, o
  mover la inclusión a `ramcast.h`).

## Fase 5 — Rendimiento del heap gestionado (solo con medición) · L

No cambiar el allocator sin números: el riesgo de regresión en Makroncast
supera el beneficio teórico.

1. Medir: `tests/test_bench.c` + un bench nuevo de patrón tipo Quake
   (miles de allocs pequeños intercalados con frees, tags de nivel, y
   `FreeTag` periódico) en PC y Flycast.
   **Ojo con Flycast:** sus tiempos no son extrapolables a hardware —
   el FS virtual elimina la latencia de seek de la SD (en hardware,
   un seek por cada `.wal` no encontrado agregaba ~1:10 al tiempo de
   carga de un mapa; en Flycast ese coste es invisible y el mapa
   carga igual que siempre). En Flycast solo valen los **contadores
   deterministas** (bloques escaneados por alloc, allocs por frame en
   un timedemo), que no dependen del host; los tiempos absolutos de
   carga/IO/caché deben medirse en hardware real vía SD/Dreamshell.
2. Candidatos, en orden de invasividad:
   - **Next-fit/roving pointer** (empezar el escaneo donde acabó el
     anterior): cambio mínimo, gran mejora con free-list larga.
   - **Grow in-place en realloc** si el siguiente bloque está libre.
   - **Best-fit** (como el zone original de Q2) o segregated lists si
     la medición lo justifica.
3. Registrar resultados en el PR/commit; mantener O(1) islands intactos.

**Aceptación:** bench antes/después en el repo; sin regresión >5% en el
patrón de nivel.

## Fase 6 — Documentación honesta · S

- README: quitar el Entity Container o marcarlo como no implementado;
  cifra de SQ solo con fuente (bench de Flycast 187 MB/s, hardware
  pendiente de medir); nota de que la validación SQ real exige DC.
- API.md: documentar el routing tag→island de `Mem_AllocTagged`, el
  comportamiento real de `Mem_FreeTag` (también islands), requisitos
  reales de `Mem_ZeroSQ`, threads/ISR (no asignar desde ISR en DC),
  límite de cabeceras dinámicas tras FIX-05.
- Unificar `RAMCAST_INTERNAL_KB` por defecto en los tres sitios
  (Makefile, `config.mk.example`, docs) y dejar una sola cifra.
- Snapshot: renombrar a "snapshot de metadatos" o completar el volcado
  de contenidos con bump de versión de formato (`snapshot.c`).

## Fase 7 — Validación en Dreamcast · M (depende de toolchain)

1. `./ramcast dc` + `make test-bin` con KOS; correr en Flycast:
   `test_ramcast`, `test_kos_coexistence`, benches SQ, y los tests de
   buffer/debug nuevos por pantalla.
2. Smoke test en hardware real vía Dreamshell (`.bin`, no `.elf`):
   bucle create/destroy dinámico, `Mem_Stats` impreso, y nivel de
   Makroncast entrando/saliendo varias veces seguidas (el escenario
   que agotaba el Internal Island).
3. Registrar en el commit: emulador vs hardware, y cualquier diferencia.

## Orden sugerido y estimación total

| Fase | Contenido | Tamaño |
|---|---|---|
| 0 | Tests sin hangs + ASan + casos rojos | S |
| 1 | FIX-01..05 (seguridad crítica) | S/M |
| 2 | FIX-06..08 (buffers/regions correctos) | M |
| 3 | FIX-09..11 (stats, invariantes, EraseTag) | S/M |
| 4 | FIX-12..13 (debug con dientes) | M |
| 5 | Rendimiento heap (medir antes) | L |
| 6 | Docs honestas | S |
| 7 | Validación DC/Flycast/hardware | M |

Total estimado: ~2-3 semanas a tiempo parcial, con las fases 0-2
cubriendo todos los bugs reproducidos. Las fases 3-4 son
endurecimiento; la 5 es opcional y solo con datos; la 6-7 cierran el
círculo documental y de hardware.

## Estado de ejecución

- **Fases 0-4 y 6: implementadas y verificadas en PC** (2026-12-10):
  `make test_pc`, `make test_debug_pc`, `make test_wrap_pc`,
  `make test_asan_pc` (incluye `test_debug` con ASan) y `make demo_pc`
  en verde; las reproducciones originales (`foreign_realloc`,
  canario de buffers, bucle create/destroy, estadísticas) ya no fallan.
  Notas de implementación: el tracker es adaptativo al tamaño del
  Internal Island (256 buckets con aviso a 16 KB; 8192 con 512 KB vía
  `./ramcast pc`), y la ventana de aliasing de handles tras reusar un
  hueco queda documentada en API.md (es inherente a handles-puntero).
- **Fase 5 (rendimiento del heap): diferida a propósito.** El plan exige
  medición previa; no se ha cambiado el allocator. Siguiente paso
  sugerido: contadores de escaneos (deterministas, válidos en
  Flycast) + tiempos solo en hardware — los tiempos de Flycast no
  representan la SD ni la caché real (ver Fase 5).
- **Fase 7: compilación DC verificada** (`./ramcast dc` y
  `./ramcast test` en el container KOSAIO, SH-4 real, sin warnings
  nuevos). Ejecución en Flycast/hardware pendiente (no había emulador
  en el entorno de revisión): correr `test_ramcast` → `test_buffers` →
  benches SQ desde Dreamshell con los `.bin` generados, y repetir el
  ciclo de entrada/salida de nivel de Makroncast.

## Fuera de alcance (explícito)

- Portar el SQ de Linux a algo más que `memset`/`memcpy` (la simulación
  PC no puede validar `PREF`; eso es Fase 7).
- Cambiar el modelo de islands o el formato del pool.
- Tocar Makroncast: los fixes mantienen firma y semántica salvo
  FIX-07 (contrato de mezcla island/buffer), que requiere aviso.
