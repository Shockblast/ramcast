#ifndef RAMCAST_PLATFORM_H
#define RAMCAST_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#if defined(PLATFORM_DREAMCAST)
#  include "dreamcast/mem.h"
#  include "dreamcast/stats.h"
#elif defined(PLATFORM_LINUX)
#  include "linux/mem.h"
#  include "linux/mutex.h"
#  include "linux/stats.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

void platform_mem_reserve(uintptr_t *start, size_t *size, size_t requested);
void platform_dump_map(void);
void platform_mutex_init(void);

#endif /* RAMCAST_PLATFORM_H */