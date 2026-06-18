#ifndef RAMCAST_MASTER_H
#define RAMCAST_MASTER_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal/cache.h"
#include "internal/lock.h"
#include "internal/file.h"
#include "internal/io.h"
#include "internal/time.h"
#include "internal/config.h"
#include "internal/canary.h"
#include "internal/audit.h"

#if defined(PLATFORM_DREAMCAST)
#  include "dreamcast/internal/sh4.h"
#endif

#include "internal/types.h"
#include "memory.h"
#include "entity.h"
#include "asset.h"

#if WITH_MEM_LOGGING
#  ifndef RAMCAST_LOG
#    define RAMCAST_LOG(...) do { if (ramcast_print_func) ramcast_print_func(__VA_ARGS__); else RAMCAST_PRINTF(__VA_ARGS__); } while(0)
#  endif
#  ifndef RAMCAST_ERROR
#    define RAMCAST_ERROR(level, ...) do { RAMCAST_LOG(__VA_ARGS__); if (level == 1) abort(); } while(0)
#  endif
#else
#  define RAMCAST_LOG(...) ((void)0)
#  define RAMCAST_ERROR(...) ((void)0)
#endif

void Mem_Stats(void);
void Mem_DumpMap(void);
void Mem_DumpTag(int tag, size_t min_size);
void Mem_SetPrintFunc(void (*func)(const char *, ...));
void Mem_SetStackSafetyMargin(size_t size);

#endif /* RAMCAST_MASTER_H */
