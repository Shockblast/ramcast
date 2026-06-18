#ifndef RAMCAST_DREAMCAST_MEM_H
#define RAMCAST_DREAMCAST_MEM_H

#include <stddef.h>
#include <stdint.h>

void dc_mem_reserve(uintptr_t *start, size_t *size, size_t requested);

#endif /* RAMCAST_DREAMCAST_MEM_H */