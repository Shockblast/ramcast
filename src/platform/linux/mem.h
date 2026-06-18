#ifndef RAMCAST_LINUX_MEM_H
#define RAMCAST_LINUX_MEM_H

#include <stddef.h>
#include <stdint.h>

void linux_mem_reserve(uintptr_t *start, size_t *size, size_t requested);

#endif /* RAMCAST_LINUX_MEM_H */