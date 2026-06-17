#ifndef RAMCAST_AUDIT_H
#define RAMCAST_AUDIT_H

#include <stddef.h>
#include <stdint.h>

/**
 * Scan system for available memory.
 * @param start Output pointer for the start of the available block
 * @param size  Output pointer for the total size of the block
 * @param stack_margin Amount of RAM to reserve at the top for stack
 */
void ram_audit(uintptr_t *start, size_t *size, size_t stack_margin, size_t requested_size);

#endif /* RAMCAST_AUDIT_H */
