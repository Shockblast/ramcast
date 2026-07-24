#ifndef RAMCAST_DREAMCAST_SQ_H
#define RAMCAST_DREAMCAST_SQ_H

#include <stddef.h>
#include <stdint.h>

void dc_mem_zero_sq(void *dest, size_t size);
void dc_mem_copy_sq(void *dest, const void *src, size_t size);
void dc_mem_set32_sq(void *dest, uint32_t val, size_t count);

#endif
