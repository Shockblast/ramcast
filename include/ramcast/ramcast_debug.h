#ifndef RAMCAST_DEBUG_H
#define RAMCAST_DEBUG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RC_DBG_NONE  0
#define RC_DBG_ERROR 1
#define RC_DBG_WARN  2
#define RC_DBG_INFO  3
#define RC_DBG_TRACE 4

#define RC_DBG_OUT_SERIAL  0x01
#define RC_DBG_OUT_FILE    0x02
#define RC_DBG_OUT_BOTH    (RC_DBG_OUT_SERIAL | RC_DBG_OUT_FILE)

/* --- Runtime configuration (only meaningful when debug lib is linked) --- */

void Mem_SetDebugLevel(int level);
void Mem_SetDebugOutput(uint32_t flags);
void Mem_SetDebugFile(const char *path);
void Mem_SetDebugCallback(void (*fn)(int level, const char *msg));

void Mem_DebugCheck(void);
void Mem_DebugLeakReport(void);
void Mem_DebugCanaryReport(void);
void Mem_DebugCrashDump(void);
void Mem_DebugSnapshot(const char *path);

/* --- IPC monitoring (RAMView). Only meaningful when server is started. ---
 * El debug companion sirve getstream de métricas/eventos a una herramienta
 * externa. v0: Linux/af_unix/TCP. Son stubs débiles si no se linkea debug. */

/* Arranca el servidor IPC sobre un socket Unix (path). Retorna 0=OK. */
int  Mem_DebugServerStartUnix(const char *socket_path);

/* Arranca el servidor IPC sobre TCP (port). Retorna 0=OK. */
int  Mem_DebugServerStartTcp(uint16_t port);

/* Detiene el servidor IPC. */
void Mem_DebugServerStop(void);

/* Alternativa sin-thread: procesa las colas del servidor IPC desde el main
 * loop de la app (en vez de que el companion use su propio hilo). */
void Mem_DebugServerPoll(void);

/* --- Internal hooks (weak overridden by libramcast_debug) --- */

/* Marca que las métricas cambiaron (dedupe + throttle a 20 Hz). */
void ramcast_debug_ipc_notify(unsigned int category);

/* Empuja un evento tipado al stream del servidor IPC (si está activo). */
void ramcast_debug_ipc_event(unsigned int category, uint64_t ptr,
                             size_t size, int tag, const char *file, int line);

void ramcast_debug_log(int level, const char *file, int line,
                       const char *fmt, ...);

void ramcast_debug_panic(const char *file, int line, const char *msg);

void ramcast_debug_canary_set(void *user_data, size_t alloc_size);

int  ramcast_debug_canary_verify(const void *user_data, size_t alloc_size);

void ramcast_debug_guard_set(uint32_t *addr, size_t count);

int  ramcast_debug_guard_verify(const uint32_t *addr, size_t count,
                                const char *island, const char *side);

void ramcast_debug_track_alloc(void *ptr, size_t size, int tag,
                               const char *file, int line);

void ramcast_debug_track_free(void *ptr);

void ramcast_debug_leak_dump(void);

void ramcast_debug_fill_init(void *ptr, size_t size);

void ramcast_debug_fill_dead(void *ptr, size_t size);

void ramcast_debug_lifecycle_init(void);

void ramcast_debug_lifecycle_shutdown(void);

void ramcast_debug_crash_dump(const char *trigger);

#ifdef __cplusplus
}
#endif

#endif /* RAMCAST_DEBUG_H */
