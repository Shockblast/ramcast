#ifndef RAMCAST_INTERNAL_TIME_H
#define RAMCAST_INTERNAL_TIME_H

#include <stdint.h>

#if defined(PLATFORM_DREAMCAST)
#  include "../dreamcast/internal/time.h"
#elif defined(PLATFORM_LINUX)
#  include "../linux/internal/time.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

#endif /* RAMCAST_INTERNAL_TIME_H */
