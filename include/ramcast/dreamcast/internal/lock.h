#ifndef RAMCAST_DREAMCAST_LOCK_H
#define RAMCAST_DREAMCAST_LOCK_H

#include <assert.h>
#include <stdint.h>

extern int      ram_irq_depth;
extern uint32_t ram_irq_saved_sr;

static RAMCAST_INLINE uint32_t ram_irq_disable(void) {
	uint32_t sr;
	__asm__ __volatile__("stc sr, %0" : "=r" (sr) : : "memory");
	/* Mask all interrupt levels, mirroring KOS arch_irq_disable(). */
	__asm__ __volatile__("ldc %0, sr" : : "r" ((sr & 0xefffff0f) | 0x000000f0) : "memory");
	return sr;
}

static RAMCAST_INLINE void ram_irq_restore(uint32_t sr) {
	__asm__ __volatile__("ldc %0, sr" : : "r" (sr) : "memory");
}

/* Disable IRQs BEFORE publishing ram_irq_depth: an interrupt/context switch
 * between the depth increment and the SR mask lets another thread see a
 * fake nested lock and run with interrupts enabled. Nested locks must not
 * overwrite ram_irq_saved_sr. */
#define RAMCAST_LOCK() do { \
	if (ram_irq_depth == 0) \
		ram_irq_saved_sr = ram_irq_disable(); \
	ram_irq_depth++; \
} while(0)

#define RAMCAST_UNLOCK() do { \
	assert(ram_irq_depth > 0); \
	if (ram_irq_depth > 0 && --ram_irq_depth == 0) \
		ram_irq_restore(ram_irq_saved_sr); \
} while(0)

#endif /* RAMCAST_DREAMCAST_LOCK_H */
