#include <stdio.h>
#include <ramcast/ramcast.h>

void test_asset_loading() {
    printf("--- Testing Asset Deduplication ---\n");
    
    /* Load the same asset twice */
    asset_h h1 = Asset_Load("models/warrior.mdl", ASSET_TAG_GLOBAL);
    asset_h h2 = Asset_Load("models/warrior.mdl", ASSET_TAG_GLOBAL);
    
    printf("  Handle 1: %lu, Data: %p\n", (unsigned long)h1, Asset_GetPointer(h1));
    printf("  Handle 2: %lu, Data: %p\n", (unsigned long)h2, Asset_GetPointer(h2));
    
    if (h1 == h2 && h1 != ASSET_INVALID) {
        printf("  Deduplication: OK ✅ (Handles match)\n");
    } else {
        printf("  Deduplication: FAILED ❌\n");
    }

    printf("\n--- Testing Level Purge Cycle ---\n");
    
    /* Simulate Level 1 Assets */
    asset_h tex1 = Asset_Load("levels/l1_floor.pvr", ASSET_TAG_LEVEL);
    Asset_Load("levels/l1_walls.pvr", ASSET_TAG_LEVEL);
    
    void *ptr1 = Asset_GetPointer(tex1);
    printf("  Level 1 loaded. Pointer: %p, Used in Tag %d: %zu bytes\n", 
           ptr1, ASSET_TAG_LEVEL, Mem_GetUsedByTag(ASSET_TAG_LEVEL));
    
    /* Wipe Level 1 */
    printf("  Purging Level 1 assets...\n");
    Asset_Purge(ASSET_TAG_LEVEL);
    
    size_t remaining = Mem_GetUsedByTag(ASSET_TAG_LEVEL);
    printf("  Used in Tag %d after purge: %zu bytes\n", ASSET_TAG_LEVEL, remaining);
    
    if (remaining == 0) {
        printf("  Purge: OK ✅ (Memory is clean)\n");
    } else {
        printf("  Purge: FAILED ❌\n");
    }
}

int main() {
    Mem_Init(0);
    Mem_InitManagedHeap(RAMCAST_MB(2));
    Asset_Init();

    printf("========== ramcast Dynamic Asset Pool Test ==========\n");
    test_asset_loading();
    printf("=====================================================\n");
    
    printf("\n[Infinite Loop for Log Reading]\n");
    while(1);
    return 0;
}
