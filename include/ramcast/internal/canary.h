#ifndef RAMCAST_CANARY_H
#define RAMCAST_CANARY_H

#include <stdint.h>
#include "sh4.h"

/* Guard Pattern Definitions */
#define GUARD_PATTERN 0xDEADBEEF

/* 
 * Note: The actual island guard size used internally is ISLAND_GUARD_SIZE (32 bytes),
 * defined in ramcast_internal.h. The GUARD_SIZE constant was removed here
 * because it was misleading — the implementation uses 32 bytes, not 256.
 */

#endif /* RAMCAST_CANARY_H */
