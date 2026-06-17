#ifndef RAMCAST_INTERNAL_FILE_H
#define RAMCAST_INTERNAL_FILE_H

#include <stddef.h>
#include <stdint.h>

#if defined(PLATFORM_DREAMCAST)
#  include "../dreamcast/internal/file.h"
#elif defined(PLATFORM_LINUX)
#  include "../linux/internal/file.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

#endif /* RAMCAST_INTERNAL_FILE_H */
