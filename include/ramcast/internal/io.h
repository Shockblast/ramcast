#ifndef RAMCAST_INTERNAL_IO_H
#define RAMCAST_INTERNAL_IO_H

#include <stddef.h>
#include <stdint.h>

#if defined(PLATFORM_DREAMCAST)
#  include "../dreamcast/internal/io.h"
#elif defined(PLATFORM_LINUX)
#  include "../linux/internal/io.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

#endif /* RAMCAST_INTERNAL_IO_H */
