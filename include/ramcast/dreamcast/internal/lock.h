#ifndef RAMCAST_DREAMCAST_LOCK_H
#define RAMCAST_DREAMCAST_LOCK_H

#include <stdint.h>

extern int      ram_irq_depth;
extern uint32_t ram_irq_saved_sr;

static RAMCAST_INLINE uint32_t ram_irq_disable(void) {
	uint32_t sr;
	__asm__ __volatile__("stc sr, %0" : "=r" (sr));
	__asm__ __volatile__("ldc %0, sr" : : "r" (sr | 0xF0) : "memory");
	return sr;
}

static RAMCAST_INLINE void ram_irq_restore(uint32_t sr) {
	__asm__ __volatile__("ldc %0, sr" : : "r" (sr) : "memory");
}

#define RAMCAST_LOCK()   do { if (ram_irq_depth++ == 0) ram_irq_saved_sr = ram_irq_disable(); } while(0)
#define RAMCAST_UNLOCK() do { if (--ram_irq_depth == 0) ram_irq_restore(ram_irq_saved_sr); } while(0)

#endif /* RAMCAST_DREAMCAST_LOCK_H */
