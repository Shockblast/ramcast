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
#include "memory.h"
#include "entity.h"
#include "asset.h"

#if defined(PLATFORM_DREAMCAST)
#  include "dreamcast/internal/sh4.h"
#endif

#if defined(WITH_SH4ZAM) && defined(__DREAMCAST__)
#  include <sh4zam/shz_mem.h>
#endif

#ifndef RAMCAST_LOG
#define RAMCAST_LOG(...) do { if (ramcast_print_func) ramcast_print_func(__VA_ARGS__); else RAMCAST_PRINTF(__VA_ARGS__); } while(0)
#endif

#ifndef RAMCAST_ERROR
#define RAMCAST_ERROR(level, ...) do { RAMCAST_LOG(__VA_ARGS__); if (level == 1) abort(); } while(0)
#endif

void ramcast_Stats(void);
void ramcast_DumpMap(void);
void ramcast_DumpTag(int tag, size_t min_size);
void ramcast_SetPrintFunc(void (*func)(const char *, ...));
void ramcast_SetStackSafetyMargin(size_t size);

#endif /* RAMCAST_MASTER_H */
