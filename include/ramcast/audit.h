#ifndef RAMCAST_AUDIT_H
#define RAMCAST_AUDIT_H

#include <stddef.h>
#include <stdint.h>

/**
 * Scan system for available memory.
 * 
 * Automatically detects RAM size (16MB vs 32MB) and finds the block
 * between the end of the program and the system stack.
 * 
 * @param start Output pointer for the start of the available block
 * @param size  Output pointer for the total size of the block
 */
void ram_audit(uintptr_t *start, size_t *size);

#endif /* RAMCAST_AUDIT_H */
