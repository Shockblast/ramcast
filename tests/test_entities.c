#include <stdio.h>
#include <assert.h>
#include <ramcast/ramcast.h>

typedef struct {
	float x, y, z;
	uint32_t id;
	char name[16];
} test_entity_t;

void test_entity_container() {
	printf("Testing Entity Container...\n");
	
	e_config_t config = {
		.name = "TestEntities",
		.entity_size = sizeof(test_entity_t),
		.max_entities = 100,
		.tag = RC_TAG_ENTITIES,
		.type = ISL_STATIC
	};

	e_container_t container = E_ContainerInit(&config);
	assert(container != NULL);
	assert(E_GetCount(container) == 0);

	/* 1. Spawn some entities */
	e_handle_t h1 = E_SpawnEntity(container);
	e_handle_t h2 = E_SpawnEntity(container);
	e_handle_t h3 = E_SpawnEntity(container);

	assert(h1 != ENTITY_INVALID_HANDLE);
	assert(h2 != ENTITY_INVALID_HANDLE);
	assert(h3 != ENTITY_INVALID_HANDLE);
	assert(E_GetCount(container) == 3);

	/* 2. Set some data */
	test_entity_t *e1 = (test_entity_t *)E_HandleToPtr(container, h1);
	test_entity_t *e2 = (test_entity_t *)E_HandleToPtr(container, h2);
	test_entity_t *e3 = (test_entity_t *)E_HandleToPtr(container, h3);

	e1->id = 1; e2->id = 2; e3->id = 3;

	/* 3. Test Swap and Pop Logic */
	printf("  Freeing middle entity (h2)...\n");
	E_FreeEntity(container, h2);
	assert(E_GetCount(container) == 2);

	/* h2 should now be invalid */
	assert(E_HandleToPtr(container, h2) == NULL);

	/* h1 and h3 should still be valid and have correct data */
	test_entity_t *re1 = (test_entity_t *)E_HandleToPtr(container, h1);
	test_entity_t *re3 = (test_entity_t *)E_HandleToPtr(container, h3);
	
	assert(re1 != NULL && re1->id == 1);
	assert(re3 != NULL && re3->id == 3);

	/* 4. Test Pool Reuse */
	printf("  Spawning new entity to verify handle reuse...\n");
	e_handle_t h4 = E_SpawnEntity(container);
	assert(h4 != ENTITY_INVALID_HANDLE);
	assert(h4 != h2); /* Generation should be different even if index is reused */
	
	test_entity_t *e4 = (test_entity_t *)E_HandleToPtr(container, h4);
	e4->id = 4;
	assert(E_GetCount(container) == 3);

	/* 5. Test Iteration */
	printf("  Testing iteration (E_ForEach)...\n");
	static uint32_t sum_ids;
	sum_ids = 0;
	void count_id(void *e) {
		sum_ids += ((test_entity_t *)e)->id;
	}
	E_ForEach(container, count_id);
	/* Entities active: h1 (id 1), h3 (id 3), h4 (id 4). Sum = 8 */
	assert(sum_ids == 8);

	printf("  ✓ Entity Container logic verified\n");
}

int main() {
	Mem_Init(0);
	printf("========== ramcast Entity Container Tests ==========\n");
	test_entity_container();
	printf("==================================================\n");
	printf("ENTITY TESTS SUCCESSFUL!\n");
	
	printf("\n[Infinite Loop for Log Reading]\n");
	while(1);
	return 0;
}
