#ifndef RAMCAST_DREAMCAST_SH4_H
#define RAMCAST_DREAMCAST_SH4_H

#include <stdint.h>

static RAMCAST_INLINE void ram_pref(const void *addr) {
	__builtin_prefetch(addr);
}

#endif /* RAMCAST_DREAMCAST_SH4_H */
