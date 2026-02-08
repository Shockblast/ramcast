#ifndef RAMCAST_RAMCAST_H
#define RAMCAST_RAMCAST_H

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

#include "ramcast/config.h"
#include "ramcast/types.h"
#include "ramcast/sh4.h"
#include "ramcast/memory.h"
#include "ramcast/canary.h"
#include "ramcast/audit.h"
#include "ramcast/entity.h"
#include "ramcast/asset.h"

#endif /* RAMCAST_RAMCAST_H */
