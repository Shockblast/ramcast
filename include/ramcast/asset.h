#ifndef RAMCAST_ASSET_H
#define RAMCAST_ASSET_H

#include <stdint.h>
#include <stddef.h>
#include "memory.h"

#define ASSET_TAG_GLOBAL    (RAMCAST_TAG_USER_BASE + 0)
#define ASSET_TAG_LEVEL     (RAMCAST_TAG_USER_BASE + 1)
#define ASSET_TAG_TEMP      (RAMCAST_TAG_USER_BASE + 2)

typedef uint32_t asset_h;
#define ASSET_INVALID 0

typedef enum {
    ASSET_TYPE_RAW,
    ASSET_TYPE_TEXTURE,
    ASSET_TYPE_MODEL
} asset_type_t;

void Asset_Init(void);
asset_h Asset_Load(const char *path, int tag);
void *Asset_GetPointer(asset_h handle);
size_t Asset_GetSize(asset_h handle);
void Asset_Unload(asset_h handle);
void Asset_Purge(int tag);

#endif /* RAMCAST_ASSET_H */
