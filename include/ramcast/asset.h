#ifndef RAMCAST_ASSET_H
#define RAMCAST_ASSET_H

#include <stdint.h>
#include <stddef.h>
#include "memory.h"

/* Predefined Asset Tags for common loading strategies (using user space) */
#define ASSET_TAG_GLOBAL    (RC_TAG_USER_BASE + 0)
#define ASSET_TAG_LEVEL     (RC_TAG_USER_BASE + 1)
#define ASSET_TAG_TEMP      (RC_TAG_USER_BASE + 2)

typedef uint32_t asset_h;
#define ASSET_INVALID 0

typedef enum {
    ASSET_TYPE_RAW,
    ASSET_TYPE_TEXTURE,
    ASSET_TYPE_MODEL
} asset_type_t;

/* Initialize the Asset System */
void Asset_Init(void);

/**
 * Load an asset from disk into a specific memory tag.
 * 
 * If the asset is already loaded in ANY tag, it will return the existing handle 
 * and increment a reference count (optional but recommended).
 * 
 * @param path  Path to the file on GD-ROM/SD (e.g., "models/hero.mdl")
 * @param tag   Memory tag/island to load into (e.g., ASSET_TAG_LEVEL)
 * @return      Handle to the asset, or ASSET_INVALID if failed
 */
asset_h Asset_Load(const char *path, int tag);

/**
 * Get the direct pointer to the asset data.
 * 
 * @param handle Handle returned by Asset_Load
 * @return       Pointer to data, or NULL if invalid
 */
void *Asset_GetPointer(asset_h handle);

/**
 * Get the size of the asset in bytes.
 */
size_t Asset_GetSize(asset_h handle);

/**
 * Unload a specific asset.
 */
void Asset_Unload(asset_h handle);

/**
 * Purge all assets associated with a tag. 
 * This uses Mem_EraseTag internally for maximum speed.
 */
void Asset_Purge(int tag);

#endif /* RAMCAST_ASSET_H */
