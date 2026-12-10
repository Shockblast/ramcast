#include <stdio.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

int main() {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("========== ramcast Stack Config Test ==========\n");

	/* Verify Default */
	assert(ramcast_stack_margin == RAMCAST_DEFAULT_STACK_MARGIN);
	printf("Default margin: %zu bytes (OK)\n", ramcast_stack_margin);

	/* Set Custom Margin (256KB) */
	size_t custom_margin = RAMCAST_KB(256);
	Mem_SetStackSafetyMargin(custom_margin);
	
	assert(ramcast_stack_margin == custom_margin);
	printf("Custom margin set: %zu bytes (OK)\n", ramcast_stack_margin);
	
	/* Initialize (must respect the pre-set margin) */
	Mem_Init(&(MemConfig){0});

	assert(ramcast_stack_margin == custom_margin);
	printf("Margin kept after Init: %zu bytes (OK)\n", ramcast_stack_margin);
	
	/* Verify internal state */
	printf("Pool allocated. Checking map...\n");
	Mem_DumpMap();
	
	printf("======================================\n");
	printf("STACK CONFIG TEST PASSED!\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_stack_config");
	screen_halt();
#elif defined(PLATFORM_LINUX)
	return 0;
#else
	while(1);
#endif
	return 0;
}
