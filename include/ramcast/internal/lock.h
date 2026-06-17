#ifndef RAMCAST_INTERNAL_LOCK_H
#define RAMCAST_INTERNAL_LOCK_H

#if defined(PLATFORM_DREAMCAST)
#  include "../dreamcast/internal/lock.h"
#elif defined(PLATFORM_LINUX)
#  include "../linux/internal/lock.h"
#else
#  error "RAMCAST: Unknown platform"
#endif

#define MANAGED_LOCK()   RAMCAST_LOCK()
#define MANAGED_UNLOCK() RAMCAST_UNLOCK()

#endif /* RAMCAST_INTERNAL_LOCK_H */
