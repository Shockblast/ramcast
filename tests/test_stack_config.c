#include <stdio.h>
#include <assert.h>
#include <ramcast.h>
#include "../src/ramcast_internal.h"

int main() {
	printf("========== ramcast Stack Config Test ==========\n");

	/* Verify Default */
	assert(ramcast_stack_margin == RC_CONFIG_DEFAULT_STACK_MARGIN);
	printf("Default margin: %zu bytes (OK)\n", ramcast_stack_margin);

	/* Set Custom Margin (256KB) */
	size_t custom_margin = MEM_KB(256);
	Mem_SetStackSafetyMargin(custom_margin);
	
	assert(ramcast_stack_margin == custom_margin);
	printf("Custom margin set: %zu bytes (OK)\n", ramcast_stack_margin);
	
	/* Initialize */
	Mem_Init(0);
	
	/* Verify internal state */
	printf("Pool allocated. Checking map...\n");
	Mem_DumpMap();
	
	printf("======================================\n");
	printf("STACK CONFIG TEST PASSED!\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
