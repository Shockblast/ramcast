/* region.c — Named memory regions (optional hierarchical breakdown).
 *
 * Optional reporting API: the application tags sub-ranges of an island
 * (e.g. within a buffer: "leafs", "faces", "lightmap") for conservative
 * hierarchical reports. `used` is a high-water mark of the range; see
 * Mem_RegionCommit(). Zero cost when unused.
 *
 * Nodes are allocated from the Internal Island so they do not consume user
 * pool memory. Destroyed nodes are recycled through a free list because the
 * Internal Island is a bump allocator and would never reclaim them.
 */
#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include <ramcast/internal/types.h>

struct ramcast_region_s *ramcast_region_head = NULL;
static struct ramcast_region_s *region_free_head = NULL;

void ramcast_region_init(void)
{
	ramcast_region_head = NULL;
	region_free_head = NULL;
}

ramcast_region_t Mem_RegionCreate(ramcast_island_t island, const char *name,
				  void *base, size_t size, int tag)
{
	struct ramcast_region_s *r;

	if (!island || !base || size == 0 || !name)
		return NULL;
	RAMCAST_LOCK();
	if (island->magic != RAMCAST_ISLAND_MAGIC) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	/* Pop a recycled node if one is available. */
	r = region_free_head;
	if (r)
		region_free_head = r->next;
	if (!r)
		r = (struct ramcast_region_s *)ramcast_internal_alloc(
			sizeof(struct ramcast_region_s), 32);
	if (!r) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	memset(r, 0, sizeof(*r));
	snprintf(r->name, sizeof(r->name), "%s", name);
	r->base = (uint8_t *)base;
	r->size = size;
	r->used = 0;
	r->tag = tag;
	r->island = island;
	r->magic = RAMCAST_REGION_MAGIC;

	r->next = ramcast_region_head;
	if (r->next)
		r->next->prev = r;
	r->prev = NULL;
	ramcast_region_head = r;
	RAMCAST_UNLOCK();
	return r;
}

void Mem_RegionDestroy(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;

	if (!r || r->magic != RAMCAST_REGION_MAGIC)
		return;
	RAMCAST_LOCK();
	if (r->magic != RAMCAST_REGION_MAGIC) {
		RAMCAST_UNLOCK();
		return;
	}
	if (r->prev)
		r->prev->next = r->next;
	else
		ramcast_region_head = r->next;
	if (r->next)
		r->next->prev = r->prev;
	r->magic = 0;

	/* Recycle the node instead of losing it in the bump pool. */
	r->prev = NULL;
	r->next = region_free_head;
	region_free_head = r;
	RAMCAST_UNLOCK();
}

void Mem_RegionClear(ramcast_island_t island)
{
	RAMCAST_LOCK();
	struct ramcast_region_s *r = ramcast_region_head;
	while (r) {
		struct ramcast_region_s *n = r->next;
		if (r->island == island)
			Mem_RegionDestroy(r);
		r = n;
	}
	RAMCAST_UNLOCK();
}

ramcast_region_t Mem_RegionCommit(void *ptr, size_t bytes)
{
	if (!ptr)
		return NULL;
	struct ramcast_region_s *r;
	uint8_t *p = (uint8_t *)ptr;
	RAMCAST_LOCK();
	r = ramcast_region_head;
	while (r) {
		if (r->magic == RAMCAST_REGION_MAGIC &&
		    p >= r->base && p < r->base + r->size) {
			/* `used` is a high-water mark: the highest offset
			 * confirmed committed in this range. Clamp without
			 * forming p+bytes (which could overflow). */
			size_t avail = (size_t)((r->base + r->size) - p);
			size_t span = bytes < avail ? bytes : avail;
			size_t end_off = (size_t)(p - r->base) + span;
			if (r->used < end_off)
				r->used = end_off;
			RAMCAST_UNLOCK();
			return r;
		}
		r = r->next;
	}
	RAMCAST_UNLOCK();
	return NULL;
}

size_t Mem_RegionUsed(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;
	if (!r)
		return 0;
	RAMCAST_LOCK();
	size_t used = (r->magic == RAMCAST_REGION_MAGIC) ? r->used : 0;
	RAMCAST_UNLOCK();
	return used;
}

void Mem_RegionReset(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;
	if (!r)
		return;
	RAMCAST_LOCK();
	if (r->magic == RAMCAST_REGION_MAGIC)
		r->used = 0;
	RAMCAST_UNLOCK();
}

size_t Mem_RegionSize(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;
	if (!r)
		return 0;
	RAMCAST_LOCK();
	size_t size = (r->magic == RAMCAST_REGION_MAGIC) ? r->size : 0;
	RAMCAST_UNLOCK();
	return size;
}

const char *Mem_RegionName(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;
	if (!r)
		return NULL;
	RAMCAST_LOCK();
	const char *name = (r->magic == RAMCAST_REGION_MAGIC) ? r->name : NULL;
	RAMCAST_UNLOCK();
	return name;
}

ramcast_region_t Mem_RegionFirst(ramcast_island_t island)
{
	RAMCAST_LOCK();
	struct ramcast_region_s *r = ramcast_region_head;
	if (island) {
		while (r && (r->magic != RAMCAST_REGION_MAGIC || r->island != island))
			r = r->next;
	}
	RAMCAST_UNLOCK();
	return r;
}

ramcast_region_t Mem_RegionNext(ramcast_region_t region)
{
	struct ramcast_region_s *r = (struct ramcast_region_s *)region;
	if (!r)
		return NULL;
	RAMCAST_LOCK();
	if (r->magic != RAMCAST_REGION_MAGIC) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	/* Filter by island like Mem_RegionFirst: the global list holds
	 * regions from every island interleaved. */
	struct ramcast_island_s *isl = r->island;
	r = r->next;
	while (r && (r->magic != RAMCAST_REGION_MAGIC || r->island != isl))
		r = r->next;
	RAMCAST_UNLOCK();
	return r;
}
