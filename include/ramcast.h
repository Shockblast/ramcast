#ifndef RAMCAST_RAMCAST_H
#define RAMCAST_RAMCAST_H

#include <stddef.h>
#include <stdint.h>

/*
 * ramcast - Modular Memory Manager for Sega Dreamcast
 * Master Header
 */

/*
 * Statistics and Debugging
 */
void Mem_Stats(void);
void Mem_DumpMap(void);
void Mem_DumpTag(int tag, size_t min_size);
void Mem_SetPrintFunc(void (*func)(const char *, ...));

#include "ramcast/config.h"
#include "ramcast/types.h"
#include "ramcast/sh4.h"
#include "ramcast/memory.h"
#include "ramcast/canary.h"
#include "ramcast/audit.h"
#include "ramcast/entity.h"
#include "ramcast/asset.h"

/* Configuration */
void Mem_SetStackSafetyMargin(size_t size);

#endif /* RAMCAST_RAMCAST_H */
