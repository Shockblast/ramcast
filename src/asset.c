#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include "ramcast_internal.h"

#define MAX_ASSETS 512
#define ASSET_NAME_LEN 32

typedef struct {
	char path[ASSET_NAME_LEN];
	void *data;
	size_t size;
	int tag;
	uint32_t hash;
	int ref_count;
} asset_entry_t;

static asset_entry_t asset_registry[MAX_ASSETS];
static int asset_count = 0;

/* Simple FNV-1a hash for paths */
static uint32_t hash_path(const char *path) {
	uint32_t hash = 2166136261u;
	while (*path) {
		hash ^= (uint8_t)*path++;
		hash *= 16777619u;
	}
	return hash;
}

void Asset_Init(void) {
	memset(asset_registry, 0, sizeof(asset_registry));
	asset_count = 0;
}

asset_h Asset_Load(const char *path, int tag) {
	uint32_t path_hash = hash_path(path);

	/* 1. Check if already loaded (Deduplication) */
	for (int i = 0; i < asset_count; i++) {
		if (asset_registry[i].hash == path_hash && strcmp(asset_registry[i].path, path) == 0) {
			asset_registry[i].ref_count++;
			return (asset_h)(i + 1);
		}
	}

	/* 2. Check for capacity */
	if (asset_count >= MAX_ASSETS) {
		RAMCAST_LOG("[ASSET ERROR] Registry full: %d assets\n", MAX_ASSETS);
		return ASSET_INVALID;
	}

	/* 3. Simulate Loading (In a real game, you would use fs_open/fs_read) */
	/* For now, we simulate a small asset allocation */
	size_t simulated_size = 1024; // Default simulated size
	void *data = Mem_AllocTagged(simulated_size, tag);
	
	if (!data) {
		RAMCAST_LOG("[ASSET ERROR] OOM loading '%s' into Tag %d\n", path, tag);
		return ASSET_INVALID;
	}

	/* Fill with dummy data for verification */
	memset(data, (int)(path_hash & 0xFF), simulated_size);

	/* 4. Register new asset */
	int idx = asset_count++;
	asset_entry_t *entry = &asset_registry[idx];
	strncpy(entry->path, path, ASSET_NAME_LEN - 1);
	entry->data = data;
	entry->size = simulated_size;
	entry->tag = tag;
	entry->hash = path_hash;
	entry->ref_count = 1;

	return (asset_h)(idx + 1);
}

void *Asset_GetPointer(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return NULL;
	return asset_registry[handle - 1].data;
}

size_t Asset_GetSize(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return 0;
	return asset_registry[handle - 1].size;
}

void Asset_Unload(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return;
	
	asset_entry_t *entry = &asset_registry[handle - 1];
	entry->ref_count--;
	
	if (entry->ref_count <= 0) {
		Mem_Free(entry->data);
		/* Shift registry to avoid holes (Simplified) */
		// In a production system, we'd use a more stable handle-to-entry mapping
	}
}

void Asset_Purge(int tag) {
	/* 1. Clean the registry first */
	for (int i = 0; i < asset_count; i++) {
		if (asset_registry[i].tag == tag) {
			asset_registry[i].data = NULL; // Memory will be erased via tag
			asset_registry[i].ref_count = 0;
			// Note: In a real system, we'd need to compress the registry
		}
	}

	/* 2. Lightning fast physical wipe of the memory */
	Mem_EraseTag(tag);
}
