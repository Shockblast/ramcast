#ifndef RAMCAST_WRAP_H
#define RAMCAST_WRAP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Optional linker --wrap interceptors for third-party malloc/free.
 *
 * The base library deliberately does NOT define __wrap_* symbols: defining
 * them would force every embedder into wrapped mode and break Valgrind/ASAN
 * workflows. Link libramcast_wrap_* (plus -Wl,--wrap=malloc,free,calloc,
 * realloc,memalign) only when you want third-party allocations routed
 * through ramcast.
 *
 *   LDFLAGS += -lramcast_wrap_pc -lramcast_pc -Wl,--wrap=malloc \
 *              -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc \
 *              -Wl,--wrap=memalign
 *
 * Do NOT add --wrap=posix_memalign: the Linux backend reserves its pool
 * with posix_memalign internally. strdup/strndup need no wrapper; they
 * call malloc, which is already intercepted.
 *
 * Tag: allocations land in the managed heap when the tag has no island,
 * or in the tag's island when one exists (with managed-heap fallback when
 * the island is full). Prefer a managed-only tag: island (bump) pointers
 * are no-ops in __wrap_free and cannot be reallocated (__wrap_realloc
 * returns NULL and preserves the old pointer, mirroring Mem_Realloc).
 *
 * Fallback: optional embedder hook consulted BEFORE ramcast, e.g. to divert
 * large cinematic frames to a scratch arena. Return NULL to decline (normal
 * path). The `zero` flag is 1 on the calloc path: the returned block must
 * already be zeroed (or the hook can Mem_Set it itself).
 */
typedef void *(*Mem_WrapFallbackFn)(size_t size, size_t align, int zero, void *ctx);

void Mem_WrapSetTag(int tag);
int  Mem_WrapGetTag(void);
void Mem_WrapSetFallback(Mem_WrapFallbackFn fn, void *ctx);
void Mem_WrapClearFallback(void);

#ifdef __cplusplus
}
#endif

#endif /* RAMCAST_WRAP_H */
