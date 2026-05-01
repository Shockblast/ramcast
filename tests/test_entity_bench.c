#include <stdio.h>
#include <ramcast.h>
#include <arch/timer.h>

#define ENTITY_COUNT 2048
#define BENCH_ITERATIONS 100

typedef struct {
	float x, y, z;
	float vx, vy, vz;
	uint32_t flags;
	char padding[4]; /* Total 32 bytes (1 cache line) */
} bench_entity_t;

/* Callback for E_ForEach */
void entity_update(void *e) {
	bench_entity_t *ent = (bench_entity_t *)e;
	ent->x += ent->vx;
	ent->y += ent->vy;
	ent->z += ent->vz;
	ent->flags |= 1;
}

void run_entity_benchmark() {
	e_config_t config = {
		.name = "BenchEntities",
		.entity_size = sizeof(bench_entity_t),
		.max_entities = ENTITY_COUNT,
		.tag = 1000,
		.type = ISL_STATIC
	};

	e_container_t container = E_ContainerInit(&config);
	if (!container) {
		printf("Failed to init container\n");
		return;
	}

	e_handle_t *handles = (e_handle_t *)Mem_Alloc(ENTITY_COUNT * sizeof(e_handle_t));

	/* 1. Benchmark Spawning (Uses SQ Zeroing) */
	printf("Benchmarking spawning of %d entities...\n", ENTITY_COUNT);
	uint64_t spawn_start = timer_ns_gettime64();
	for (int i = 0; i < ENTITY_COUNT; i++) {
		handles[i] = E_SpawnEntity(container);
	}
	uint64_t spawn_end = timer_ns_gettime64();
	uint64_t spawn_total_ns = spawn_end - spawn_start;
	printf("  Spawn Total time: %llu ns\n", spawn_total_ns);
	printf("  Spawn Per entity: %llu ns\n", spawn_total_ns / ENTITY_COUNT);

	printf("\nBenchmarking iteration of %d entities (%d iterations)...\n", ENTITY_COUNT, BENCH_ITERATIONS);

	/* 2. Benchmark E_ForEach (Optimized Linear Access) */
	uint64_t start = timer_ns_gettime64();
	for (int i = 0; i < BENCH_ITERATIONS; i++) {
		E_ForEach(container, entity_update);
	}
	uint64_t end = timer_ns_gettime64();
	
	uint64_t total_ns = end - start;
	uint64_t avg_ns = total_ns / BENCH_ITERATIONS;
	uint64_t per_entity_ns = avg_ns / ENTITY_COUNT;

	printf("  Total time (avg): %llu ns\n", avg_ns);
	printf("  Per entity (avg): %llu ns\n", per_entity_ns);
	
	/* Calculate throughput */
	float mpps = (float)ENTITY_COUNT / (avg_ns / 1000.0f); // Entities per microsecond
	printf("  Throughput      : %.2f million entities/sec\n", mpps * 1000.0f / 1000.0f);

	/* 3. Benchmark Freeing (Uses SQ Copy for Swap and Pop) */
	printf("\nBenchmarking deletion (Freeing) of %d entities...\n", ENTITY_COUNT);
	
	uint64_t free_start = timer_ns_gettime64();
	for (int i = 0; i < ENTITY_COUNT; i++) {
		/* Freeing each handle will trigger Swap and Pop internally */
		E_FreeEntity(container, handles[i]);
	}
	uint64_t free_end = timer_ns_gettime64();
	
	uint64_t free_total_ns = free_end - free_start;
	printf("  Free Total time: %llu ns\n", free_total_ns);
	printf("  Free Per entity: %llu ns\n", free_total_ns / ENTITY_COUNT);

	Mem_Free(handles);

	printf("\n[Technical Note: This takes advantage of SH-4 L1 Cache and Automatic Prefetching]\n");
}

int main() {
	Mem_Init(0);
	/* Need enough memory for 2048 entities of 32 bytes each + overhead */
	Mem_InitManagedHeap(1 * 1024 * 1024);

	printf("========== ramcast Entity Performance Bench ==========\n");
	run_entity_benchmark();
	printf("====================================================\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
