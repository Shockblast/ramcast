#include <stdio.h>
#include <string.h>
#include <ramcast.h>
#include "ramcast_internal.h"

#ifdef PLATFORM_PC
#else
#include <kos/fs.h>
#endif

#define MAX_ASSETS 512
#define ASSET_NAME_LEN 128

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

static int asset_read_file(const char *path, void **out_data, size_t *out_size) {
#ifdef PLATFORM_PC
	FILE *fp = fopen(path, "rb");
	if (!fp) return -1;

	fseek(fp, 0, SEEK_END);
	long sz = ftell(fp);
	if (sz <= 0) { fclose(fp); return -1; }
	fseek(fp, 0, SEEK_SET);

	void *buf = Mem_Alloc((size_t)sz);
	if (!buf) { fclose(fp); return -1; }

	size_t got = fread(buf, 1, (size_t)sz, fp);
	fclose(fp);

	if (got != (size_t)sz) { Mem_Free(buf); return -1; }

	*out_data = buf;
	*out_size = (size_t)sz;
	return 0;
#else
	int fd = fs_open(path, O_RDONLY);
	if (fd < 0) return -1;

	size_t sz = fs_total(fd);
	if (sz == 0) { fs_close(fd); return -1; }

	void *buf = Mem_Alloc(sz);
	if (!buf) { fs_close(fd); return -1; }

	size_t got = fs_read(fd, buf, sz);
	fs_close(fd);

	if (got != sz) { Mem_Free(buf); return -1; }

	*out_data = buf;
	*out_size = sz;
	return 0;
#endif
}

static int asset_find_free_slot(void) {
	for (int i = 0; i < asset_count; i++) {
		if (asset_registry[i].path[0] == '\0')
			return i;
	}
	if (asset_count < MAX_ASSETS)
		return asset_count++;
	return -1;
}

asset_h Asset_Load(const char *path, int tag) {
	uint32_t path_hash = hash_path(path);

	for (int i = 0; i < asset_count; i++) {
		if (asset_registry[i].path[0] == '\0') continue;
		if (asset_registry[i].hash == path_hash && strcmp(asset_registry[i].path, path) == 0) {
			asset_registry[i].ref_count++;
			return (asset_h)(i + 1);
		}
	}

	int idx = asset_find_free_slot();
	if (idx < 0) {
		RAMCAST_LOG("[ASSET ERROR] Registry full: %d assets\n", MAX_ASSETS);
		return ASSET_INVALID;
	}

	asset_entry_t *entry = &asset_registry[idx];

	void *data;
	size_t size;
	if (asset_read_file(path, &data, &size) != 0) {
		RAMCAST_LOG("[ASSET ERROR] Failed to load '%s'\n", path);
		return ASSET_INVALID;
	}

	strncpy(entry->path, path, ASSET_NAME_LEN - 1);
	entry->data = data;
	entry->size = size;
	entry->tag = tag;
	entry->hash = path_hash;
	entry->ref_count = 1;

	return (asset_h)(idx + 1);
}

void *Asset_GetPointer(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return NULL;
	asset_entry_t *entry = &asset_registry[handle - 1];
	return entry->path[0] ? entry->data : NULL;
}

size_t Asset_GetSize(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return 0;
	asset_entry_t *entry = &asset_registry[handle - 1];
	return entry->path[0] ? entry->size : 0;
}

void Asset_Unload(asset_h handle) {
	if (handle == ASSET_INVALID || handle > (asset_h)asset_count) return;

	asset_entry_t *entry = &asset_registry[handle - 1];
	if (entry->path[0] == '\0') return;

	entry->ref_count--;
	if (entry->ref_count <= 0) {
		Mem_Free(entry->data);
		entry->path[0] = '\0';
		entry->data = NULL;
		entry->size = 0;
		entry->hash = 0;
	}
}

void Asset_Purge(int tag) {
	for (int i = 0; i < asset_count; i++) {
		if (asset_registry[i].tag == tag && asset_registry[i].path[0] != '\0') {
			Mem_Free(asset_registry[i].data);
			asset_registry[i].path[0] = '\0';
			asset_registry[i].data = NULL;
			asset_registry[i].size = 0;
			asset_registry[i].ref_count = 0;
		}
	}

	/* Free any remaining managed heap / island blocks with this tag.
	 * Use Mem_FreeTag (not EraseTag) — we only need deallocation,
	 * not a security wipe. */
	Mem_FreeTag(tag);
}
