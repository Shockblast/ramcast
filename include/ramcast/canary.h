#ifndef RAMCAST_CANARY_H
#define RAMCAST_CANARY_H

#include <stdint.h>
#include "sh4.h"

/* Guard Pattern Definitions */
#define GUARD_PATTERN 0xDEADBEEF
#define GUARD_SIZE    256  /* 256 bytes of guards at each boundary */

/* 
 * We could also put here generic check functions if we want to 
 * make them public, but for now they stay internal.
 */

#endif /* RAMCAST_CANARY_H */
