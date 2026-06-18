#ifndef RAMCAST_INTERNAL_AUDIT_H
#define RAMCAST_INTERNAL_AUDIT_H

#include <stddef.h>
#include <stdint.h>

void ramcast_audit(uintptr_t *start, size_t *size, size_t stack_margin, size_t requested_size);

#endif /* RAMCAST_INTERNAL_AUDIT_H */
