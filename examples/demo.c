#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

typedef struct {
	float x, y, z;
	int health;
} Player;

int main(void) {
	printf("=== ramcast Demo ===\n\n");

	/* Init — auto-size pool, 1MB managed heap */
	Mem_Init(0);
	Mem_InitManagedHeap(RAMCAST_MB(1));

	/* Islands */
	mem_island_t world = Mem_CreateIsland("World", RAMCAST_MB(2), 10, ISL_STATIC);
	Mem_CreateIsland("Temporary", RAMCAST_KB(512), 20, ISL_TRANSIENT);
	printf("Islands created.\n");

	/* Island alloc + SQ zero */
	void *map = Mem_IslandAlloc(world, RAMCAST_MB(1));
	Mem_ZeroSQ(map, RAMCAST_MB(1));
	printf("Map data: 1MB zeroed via Store Queue.\n");

	/* Island alloc + SQ copy */
	void *backup = Mem_IslandAlloc(world, RAMCAST_MB(1));
	Mem_CopySQ(backup, map, RAMCAST_MB(1));
	printf("Map backed up via SQ copy.\n");

	/* Managed heap */
	int *arr = Mem_Alloc(10 * sizeof(int));
	for (int i = 0; i < 10; i++) arr[i] = i * i;
	int *bigger = Mem_Realloc(arr, 20 * sizeof(int));
	printf("Managed heap: realloc'd array, arr[5]=%d.\n", bigger[5]);

	Mem_Free(bigger);

	/* Tagged alloc + bulk erase */
	void *secret = Mem_AllocTagged(256, 99);
	memcpy(secret, "sensitive data", 14);
	Mem_EraseTag(99);
	printf("Tagged block: allocated, written, erased via SQ.\n");

	/* Entity container */
	e_config_t ecfg = {
		.name = "Players",
		.entity_size = sizeof(Player),
		.max_entities = 64,
		.tag = 30,
		.type = ISL_STATIC,
	};
	e_container_t ec = E_ContainerInit(&ecfg);

	e_handle_t h1 = E_SpawnEntity(ec);
	Player *p = E_HandleToPtr(ec, h1);
	p->x = 1.0f; p->y = 2.0f; p->z = 3.0f; p->health = 100;

	E_SpawnEntity(ec);
	printf("Entities: %lu active.\n", E_GetCount(ec));

	E_FreeEntity(ec, h1);
	printf("After free: %lu active.\n", E_GetCount(ec));

	/* Guard check */
	Mem_CheckAllGuards();

	/* Stats */
	Mem_Stats();

	printf("\n=== Demo OK ===\n");
#ifdef PLATFORM_LINUX
	return 0;
#else
	while (1);
#endif
}
