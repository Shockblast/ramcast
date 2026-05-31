#ifndef RAMCAST_CONFIG_H
#define RAMCAST_CONFIG_H

/*
 * ramcast Configuration
 * 
 * Note: Memory sizes are now auto-detected by audit.c
 */

/* 
 * Safety Margins
 */
#define MAX_SINGLE_ALLOC_MB   8      /* Sanity check for massive allocations */
#ifndef PLATFORM_PC
/*
 * KOS_HEAP_SAFETY_MARGIN is UNUSED since ramcast now reserves its pool
 * via sbrk() at init. KOS's mm_sbrk can never grow into the pool.
 * Kept for backward compatibility with existing config files.
 */
#define KOS_HEAP_SAFETY_MARGIN (MEM_KB(64))
#define STACK_SAFETY_MARGIN    (MEM_MB(1))   /* DEPRECATED: Use Mem_SetStackSafetyMargin() */
#define RC_CONFIG_DEFAULT_STACK_MARGIN (MEM_MB(1))

/* 
 * Hardware Constants
 */
#define RAM_BASE_ADDRESS      0x8c000000
#define SH4_CACHE_LINE        32
#else
#define KOS_HEAP_SAFETY_MARGIN 0
#define STACK_SAFETY_MARGIN    (32 * 1024)
#define RC_CONFIG_DEFAULT_STACK_MARGIN (32 * 1024)
#define RAM_BASE_ADDRESS      0
#define SH4_CACHE_LINE        32
#endif

/* 
 * DEFAULT_SYSTEM_HEAP_SIZE
 * This is the size of the 'System' island created on Mem_Init().
 * It is used for general purpose Mem_Alloc calls.
 */
#define DEFAULT_SYSTEM_HEAP_SIZE (MEM_MB(4)) /* 4MB */

#endif /* RAMCAST_CONFIG_H */
