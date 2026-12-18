#ifndef RAMCAST_MASTER_H
#define RAMCAST_MASTER_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h> /* RAMCAST_ERROR(1,...) expands to abort() */

#include "internal/cache.h"
#include "internal/lock.h"
#include "internal/file.h"
#include "internal/io.h"
#include "internal/time.h"
#include "internal/config.h"
#include "internal/canary.h"
#include "internal/audit.h"
#include "ramcast_debug.h"

#if defined(PLATFORM_DREAMCAST)
#  include "dreamcast/internal/sh4.h"
#endif

#include "internal/types.h"
#include "memory.h"

#if WITH_MEM_LOGGING
#  ifndef RAMCAST_LOG
#    define RAMCAST_LOG(...) do { RAMCAST_PRINTF(__VA_ARGS__); } while(0)
#  endif
#else
#  ifndef RAMCAST_LOG
#    define RAMCAST_LOG(...) ((void)0)
#  endif
#endif

/* Fatal consistency errors must never be compiled away just because logging
 * is disabled: Mem_Check()/heap-magic checks rely on level 1 aborting. */
#ifndef RAMCAST_ERROR
#  define RAMCAST_ERROR(level, ...) \
	do { RAMCAST_LOG(__VA_ARGS__); if ((level) == 1) abort(); } while (0)
#endif

void Mem_SetStackSafetyMargin(size_t size);

#endif /* RAMCAST_MASTER_H */
