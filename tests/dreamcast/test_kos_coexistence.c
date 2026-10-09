#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <ramcast/ramcast.h>
#include <arch/arch.h>
#include <arch/timer.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#endif

/* ════════════════════════════════════════════════════════════
   CONFIG
   Override via CUSTOM_CFLAGS:
     make CUSTOM_CFLAGS="-DSTACK_PRESSURE=1 -DGLDC_SIM=1" test
   ════════════════════════════════════════════════════════════ */

#ifndef KOS_PRE_RESERVE_MB
#define KOS_PRE_RESERVE_MB     0
#endif
#ifndef STACK_MARGIN_KB
#define STACK_MARGIN_KB        2048
#endif
#ifndef MANAGED_HEAP_MB
#define MANAGED_HEAP_MB        3
#endif
#ifndef HUNK_POOL_MB
#define HUNK_POOL_MB           5
#endif
#ifndef STRESS_ROUNDS
#define STRESS_ROUNDS          500
#endif
#ifndef STACK_PRESSURE
#define STACK_PRESSURE         0
#endif
#ifndef GLDC_SIM
#define GLDC_SIM               0
#endif

#define U32 "%lu"
#define X32 "%08lx"

static uint32_t get_sp(void) {
    uint32_t sp;
    asm("mov r15, %0" : "=r"(sp));
    return sp;
}

static void measure(const char *tag) {
    struct mallinfo mi = mallinfo();
    printf("[%-20s] sbrk=" U32 "KB uord=" U32 "KB ford=" U32 "KB stack=" U32 "KB\n",
           tag,
           ((uint32_t)sbrk(0) - 0x8c000000) / 1024,
           (uint32_t)mi.uordblks / 1024,
           (uint32_t)mi.fordblks / 1024,
           (_arch_mem_top - get_sp()) / 1024);
}

/* ─── Stack pressure (simulates a deep Quake 2 call stack) ─── */
#if STACK_PRESSURE
static int stack_base;

static void __attribute__((noinline, noclone)) push_stack(int depth, int max_depth) {
    uint8_t buf[256];
    memset(buf, depth & 0xff, sizeof(buf));

    uint32_t sp = get_sp();
    if (depth == 0) stack_base = sp;

    volatile int cond = (stack_base - sp) > 0;
    if (cond) (void)buf;

    if (depth < max_depth)
        push_stack(depth + 1, max_depth);
}
#endif

/* ──── GLdc sim (reserves ~500KB on the KOS heap like GLdc does) ─── */
#if GLDC_SIM
static void *gldc_bufs[10];
static int gldc_n = 0;

static void sim_gldc_init(void) {
    gldc_bufs[gldc_n++] = malloc(70 * 1024);
    gldc_bufs[gldc_n++] = malloc(256 * 1024);
    gldc_bufs[gldc_n++] = malloc(98 * 1024);
    gldc_bufs[gldc_n++] = malloc(196 * 1024);
}

static void sim_gldc_free(void) {
    for (int i = 0; i < gldc_n; i++) free(gldc_bufs[i]);
    gldc_n = 0;
}
#endif

static void print_cfg(void) {
    printf("\n========================================\n");
    printf("    ramcast -- KOS Coexistence Test\n");
    printf("========================================\n");
    printf("Total RAM:       " U32 " MB (0x8c000000 - " X32 ")\n",
           (_arch_mem_top - 0x8c000000) / 1048576, _arch_mem_top);
    printf("KOS pre-reserve: %d MB\n", KOS_PRE_RESERVE_MB);
    printf("Stack margin:    %d KB\n", STACK_MARGIN_KB);
    printf("Managed heap:    %d MB\n", MANAGED_HEAP_MB);
    printf("Hunk island:     %d MB\n", HUNK_POOL_MB);
    printf("Stress rounds:   %d\n", STRESS_ROUNDS);
    printf("Stack pressure:  %s\n", STACK_PRESSURE ? "YES" : "no");
    printf("GLdc simulation: %s\n", GLDC_SIM ? "YES" : "no");
    printf("\n");
}

int main(void) {
#ifdef PLATFORM_DREAMCAST
    screen_init();
#endif
    uint32_t total_ram = _arch_mem_top - 0x8c000000;
    uint32_t margin_total = STACK_MARGIN_KB * 1024;
    uint32_t pool_top = 0;
    int warn_count = 0;

    print_cfg();

    /* ══════════════════════════════════════════════════════
       PHASE 0: Baseline
       ══════════════════════════════════════════════════════ */
    printf("--- PHASE 0: Baseline ---\n");
    uint32_t sbrk_0 = (uint32_t)sbrk(0);

#if GLDC_SIM
    printf("  [GLdc sim] reserving ~500KB on KOS heap...\n");
    sim_gldc_init();
#endif
    measure("pre-ramcast");

#if GLDC_SIM
    sim_gldc_free();
    measure("post-gldc-free");
#endif

    /* Optional reservation */
    void *kos_sim = NULL;
    if (KOS_PRE_RESERVE_MB > 0) {
        kos_sim = malloc(KOS_PRE_RESERVE_MB * 1048576);
        if (!kos_sim) {
            printf("ERROR: Could not reserve %d MB!\n", KOS_PRE_RESERVE_MB);
            while(1);
        }
        memset(kos_sim, 0xAA, KOS_PRE_RESERVE_MB * 1048576);
        printf("  KOS reservation: %d MB @ %p\n", KOS_PRE_RESERVE_MB, kos_sim);
        measure("post-reserve");
    }

    /* ══════════════════════════════════════════════════════
       PHASE 1: Ramcast init
       ══════════════════════════════════════════════════════ */
    printf("\n--- PHASE 1: Ramcast Init ---\n");

    Mem_SetStackSafetyMargin(margin_total);
    Mem_Init(&(MemConfig){ .heap_size = MANAGED_HEAP_MB * 1048576 });

    if (!ramcast_pool) {
        printf("ERROR: Mem_Init failed!\n");
        while(1);
    }

    pool_top = (uint32_t)(ramcast_pool + ramcast_pool_total);

    printf("  Pool base:      0x%08x\n",   (unsigned int)(uintptr_t)ramcast_pool);
    printf("  Pool size:      " U32 " KB (" U32 " MB)\n",
           (uint32_t)(ramcast_pool_total / 1024),
           (uint32_t)(ramcast_pool_total / 1048576));
    printf("  Pool top:       0x%08x\n",   (unsigned int)pool_top);
    printf("  Stack ceiling:  0x%08x (margin=" U32 "KB)\n",
           (unsigned int)(_arch_mem_top - (uint32_t)ramcast_stack_margin),
           (uint32_t)(ramcast_stack_margin / 1024));
    printf("  Gap pool->stack: " U32 " KB\n",
           (_arch_mem_top - pool_top) / 1024);

    measure("post-ramcast");

    /* How much sbrk grew since PHASE 0 */
    uint32_t sbrk_after_init = (uint32_t)sbrk(0);
    if (sbrk_after_init > sbrk_0)
        printf("  sbrk grew " U32 "KB during init\n",
               (sbrk_after_init - sbrk_0) / 1024);

    /* ══════════════════════════════════════════════════════
       PHASE 2: Islands
       ══════════════════════════════════════════════════════ */
    printf("\n--- PHASE 2: Islands ---\n");

    if (!ramcast_fast_head) {
        printf("ERROR: Mem_InitManagedHeap failed!\n");
        while(1);
    }

    mem_island_t hunk = Mem_CreateIsland("HunkSim",
                                          HUNK_POOL_MB * 1048576,
                                          99, ISL_TRANSIENT);
    if (!hunk) {
        printf("ERROR: Could not create Hunk island!\n");
        while(1);
    }

    printf("  Managed heap:   %p - %p (%d MB)\n",
           (void*)ramcast_fast_head, (void*)ramcast_managed_heap_end, MANAGED_HEAP_MB);
    printf("  Hunk island:    base=%p size=%d MB\n",
           hunk->base, HUNK_POOL_MB);

    measure("post-islands");
    printf("\n--- MAP DUMP (post-init) ---\n");
    Mem_DumpMap();

    /* ══════════════════════════════════════════════════════
       PHASE 2.5: Stack pressure test
       ══════════════════════════════════════════════════════ */
#if STACK_PRESSURE
    printf("\n--- PHASE 2.5: Stack Pressure ---\n");
    uint32_t sp_before = get_sp();

    for (int frame = 0; frame < 80; frame++)
        push_stack(0, 10);

    uint32_t sp_after = get_sp();
    uint32_t stack_peak = _arch_mem_top - sp_after;
    printf("  Peak stack after pressure: " U32 " KB\n", stack_peak / 1024);

    if (stack_peak >= margin_total) {
        printf("  CRITICAL: Stack used " U32 " KB of %d KB margin!\n",
               stack_peak / 1024, STACK_MARGIN_KB);
        warn_count++;
    } else {
        printf("  Margin consumed: " U32 " KB of %d KB (%.0f%%)\n",
               stack_peak / 1024, STACK_MARGIN_KB,
               ((float)stack_peak / margin_total) * 100.0f);
    }
#else
    uint32_t stack_peak = _arch_mem_top - get_sp();
#endif

    /* ══════════════════════════════════════════════════════
       PHASE 3: Stress
       ══════════════════════════════════════════════════════ */
    printf("\n--- PHASE 3: Stress (%d cycles) ---\n", STRESS_ROUNDS);

    uint32_t peak_stack = stack_peak;
    uint32_t peak_sbrk  = (uint32_t)sbrk(0);
    uint32_t prev_sbrk  = peak_sbrk;
    int kos_fails = 0, managed_fails = 0, hunk_fails = 0;

    for (int i = 0; i < STRESS_ROUNDS; i++) {
        void *p = Mem_Alloc((rand() % 16384) + 64);
        if (!p) managed_fails++;

        void *h = NULL;
        if (i % 3 == 0) {
            h = Mem_IslandAlloc(hunk, (rand() % 131072) + 1024);
            if (!h) hunk_fails++;
        }

        void *k = malloc((rand() % 4096) + 32);
        if (!k) kos_fails++;
        else free(k);

        if (i % 10 == 0) {
            uint32_t sbrk_now = (uint32_t)sbrk(0);
            uint32_t stk_now  = _arch_mem_top - get_sp();
            if (sbrk_now > peak_sbrk)  peak_sbrk  = sbrk_now;
            if (stk_now  > peak_stack) peak_stack = stk_now;

            /* How much of the margin is consumed:
               - sbrk growing past the pool top
               - stack growing down from _arch_mem_top
               Both eat into the margin. */
            uint32_t sbrk_above = sbrk_now > pool_top ? sbrk_now - pool_top : 0;
            uint32_t margin_used = sbrk_above + stk_now;
            uint32_t margin_left = margin_total > margin_used
                                 ? margin_total - margin_used : 0;

            /* Log only on change */
            if (sbrk_now != prev_sbrk) {
                int pct = (int)(((float)(margin_total - margin_left)
                                   / margin_total) * 100.0f);
                printf("  [cycle %d] sbrk grew, margin=%dKB (%d%%)\n",
                       i, (int)(margin_left / 1024), pct);
                prev_sbrk = sbrk_now;
            }

            if (margin_left < margin_total / 4) {
                printf("  CRITICAL cycle %d: only " U32 "KB of margin left!\n",
                       i, margin_left / 1024);
                warn_count++;
            }
        }

        if (i > 0 && i % 50 == 0) {
            Mem_ClearIsland(hunk);
            Mem_FreeTag(99);
        }

        if (p) Mem_Free(p);
    }

    /* ══════════════════════════════════════════════════════
       PHASE 4: Report
       ══════════════════════════════════════════════════════ */
    printf("\n=======================================\n");
    printf("  FINAL REPORT\n");
    printf("=======================================\n");

    uint32_t sbrk_final = (uint32_t)sbrk(0);
    uint32_t stk_final  = _arch_mem_top - get_sp();
    uint32_t sbrk_above = sbrk_final > pool_top ? sbrk_final - pool_top : 0;
    uint32_t margin_used_report = sbrk_above + stk_final;
    uint32_t margin_left   = margin_total > margin_used_report
                           ? margin_total - margin_used_report : 0;

    uint32_t sbrk_peak_above = peak_sbrk > pool_top ? peak_sbrk - pool_top : 0;

    printf("\n--- Memory ---\n");
    printf("  Sbrk (abs):       0x%08x\n", (unsigned int)sbrk_final);
    printf("  Sbrk (rel):       " U32 " KB (from 0x8c000000)\n",
           (sbrk_final - 0x8c000000) / 1024);
    printf("  Sbrk over pool:   " U32 " KB peak\n", sbrk_peak_above / 1024);
    printf("  Peak stack:       " U32 " KB\n", peak_stack / 1024);
    printf("  Ramcast pool:     " U32 " KB (" U32 " MB)\n",
           (uint32_t)(ramcast_pool_total / 1024),
           (uint32_t)(ramcast_pool_total / 1048576));
    MemStats st;
    Mem_GetStats(&st);
    printf("  Pool used:        " U32 " KB\n",
           (uint32_t)st.total_used / 1024);

    printf("\n--- Stack margin ---\n");
    printf("  Total:            %d KB\n", STACK_MARGIN_KB);
    printf("  Consumed:         " U32 " KB\n",
           (margin_total - margin_left) / 1024);
    printf("  Remaining:        " U32 " KB\n", margin_left / 1024);

    printf("\n--- Alloc failures ---\n");
    printf("  Mem_Alloc:        %d\n", managed_fails);
    printf("  Mem_IslandAlloc:  %d\n", hunk_fails);
    printf("  KOS malloc:       %d\n", kos_fails);

    if (warn_count > 0)
        printf("\nCRITICAL events (margin <25%%): %d\n", warn_count);
    else
        printf("\nNo critical events.\n");

    /* Hypothetical scenarios to guide margin choice */
    uint32_t total_used  = (sbrk_final - 0x8c000000) + stk_final;
    uint32_t libre = total_ram > total_used ? total_ram - total_used : 0;
    printf("\n--- Hypothetical ---\n");
    printf("  Total free now: " U32 " KB (" U32 " MB)\n",
           libre / 1024, libre / 1048576);
    if (libre > 1048576)
        printf("  With margin=1MB: pool=" U32 " KB\n",
               (libre - 1048576) / 1024);
    if (libre > 2*1048576)
        printf("  With margin=2MB: pool=" U32 " KB\n",
               (libre - 2*1048576) / 1024);
    if (libre > 4*1048576)
        printf("  With margin=4MB: pool=" U32 " KB\n",
               (libre - 4*1048576) / 1024);

    printf("\n--- MAP DUMP (final) ---\n");
    Mem_DumpMap();
    Mem_Stats(stdout, 0);

    if (kos_sim) free(kos_sim);
#if GLDC_SIM
    sim_gldc_free();
#endif

    printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
    screen_verdict(warn_count == 0 && managed_fails == 0 && hunk_fails == 0,
                   "test_kos_coexistence");
    screen_halt();
#else
    while(1);
#endif
    return 0;
}
