#ifndef RAMCAST_LINUX_IO_H
#define RAMCAST_LINUX_IO_H

#include <stdio.h>

#define RAMCAST_PRINTF(...) printf(__VA_ARGS__)

static RAMCAST_INLINE void ram_cache_inval(void *start, size_t size) { (void)start; (void)size; }
static RAMCAST_INLINE void ram_cache_wback_inval(void *start, size_t size) { (void)start; (void)size; }
static RAMCAST_INLINE void ram_cache_wback(void *start, size_t size) { (void)start; (void)size; }

#endif /* RAMCAST_LINUX_IO_H */
