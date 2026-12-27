#include <stdint.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

static RAMCAST_INLINE uint32_t ptr_hash(void *ptr, uint32_t buckets) {
	uintptr_t v = (uintptr_t)ptr;
	v = (v >> 5) ^ (v << 17);
	v = v * 0x9E3779B9u;
	return buckets ? (uint32_t)(v % buckets) : 0;
}

void debug_tracker_init(void) {
	if (debug_tracker) return;

	/* Adapt the table to whatever Internal Island was carved: the
	 * full DEBUG_TRACKER_BUCKETS needs ~320 KB on PC64 / ~192 KB on
	 * Dreamcast, far above the 8 KB release default. Pick the
	 * largest power of two that fits what is actually available,
	 * and say so loudly instead of failing silently. */
	size_t avail = 0;
	if (ramcast_internal_base && ramcast_internal_size > ramcast_internal_used)
		avail = ramcast_internal_size - ramcast_internal_used;

	/* Reserve space for the tracker struct itself plus padding. */
	if (avail > 1024) avail -= 1024; else avail = 0;
	size_t max_buckets = avail / sizeof(debug_tracker_slot_t);
	uint32_t buckets = 64;
	while (buckets * 2u <= DEBUG_TRACKER_BUCKETS &&
	       (size_t)(buckets * 2u) <= max_buckets)
		buckets *= 2u;

	if (max_buckets < 64) {
		debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
		                "debug tracker DISABLED: internal island too small "
		                "(%zu KB); rebuild with RAMCAST_INTERNAL_KB=512 for tracking.",
		                ramcast_internal_size / 1024);
		return;
	}

	debug_tracker_t *t = (debug_tracker_t *)ramcast_internal_alloc(
		sizeof(*t), 32);
	if (!t) {
		debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
		                "debug tracker DISABLED: out of internal memory");
		return;
	}
	memset(t, 0, sizeof(*t));

	t->slots = (debug_tracker_slot_t *)ramcast_internal_alloc(
		(size_t)buckets * sizeof(debug_tracker_slot_t), 32);
	if (!t->slots) {
		debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
		                "debug tracker DISABLED: out of internal memory");
		return;
	}
	memset(t->slots, 0, (size_t)buckets * sizeof(debug_tracker_slot_t));
	t->bucket_count = buckets;

	for (uint32_t i = 0; i < buckets; i++) {
		t->slots[i].alloc_id = DEBUG_TRACKER_INVALID;
	}

	debug_tracker = t;

	if (buckets < DEBUG_TRACKER_BUCKETS) {
		debug_log_write(RC_DBG_WARN, __FILE__, __LINE__,
		                "Leak tracker limited to %u buckets (internal island %zu KB); "
		                "rebuild with RAMCAST_INTERNAL_KB=512 for %d.",
		                buckets, ramcast_internal_size / 1024,
		                DEBUG_TRACKER_BUCKETS);
	} else {
		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "Leak tracker ready (%u buckets).", buckets);
	}
}

void debug_tracker_destroy(void) {
	if (!debug_tracker) return;
	debug_tracker = NULL;
}

void debug_tracker_add(void *ptr, size_t size, int tag,
                       const char *file, int line)
{
	if (!debug_tracker || !debug_tracker->slots || !debug_tracker->bucket_count) return;
	if (!ptr) return;

	uint32_t buckets = debug_tracker->bucket_count;
	uint32_t bucket = ptr_hash(ptr, buckets);

	for (uint32_t attempt = 0; attempt < buckets; attempt++) {
		uint32_t idx = (bucket + attempt) % buckets;
		if (debug_tracker->slots[idx].alloc_id == DEBUG_TRACKER_INVALID) {
			debug_tracker->slots[idx].ptr      = ptr;
			debug_tracker->slots[idx].size     = size;
			debug_tracker->slots[idx].tag      = tag;
			debug_tracker->slots[idx].alloc_id = ++debug_tracker->alloc_counter;
			debug_tracker->slots[idx].file     = file;
			debug_tracker->slots[idx].line     = line;
			debug_tracker->entry_count++;
			debug_log_write(RC_DBG_TRACE, file, line,
			                "track[%u] alloc %p size=%zu tag=%d",
			                debug_tracker->slots[idx].alloc_id,
			                ptr, size, tag);
			return;
		}
	}

	debug_log_write(RC_DBG_WARN, __FILE__, __LINE__,
	                "Tracker table full (%u entries). Allocation %p not tracked.",
	                buckets, ptr);
}

static void debug_tracker_delete_at(debug_tracker_t *t, uint32_t hole) {
	uint32_t buckets = t->bucket_count;
	uint32_t i = (hole + 1) % buckets;
	while (t->slots[i].alloc_id != DEBUG_TRACKER_INVALID) {
		uint32_t home = ptr_hash(t->slots[i].ptr, buckets);
		uint32_t dist_hole = (hole + buckets - home) % buckets;
		uint32_t dist_i = (i + buckets - home) % buckets;
		if (dist_hole < dist_i) {
			t->slots[hole] = t->slots[i];
			t->slots[i].alloc_id = DEBUG_TRACKER_INVALID;
			hole = i;
		}
		i = (i + 1) % buckets;
	}
	t->slots[hole].alloc_id = DEBUG_TRACKER_INVALID;
	t->slots[hole].ptr = NULL;
}

void debug_tracker_remove(void *ptr) {
	if (!debug_tracker || !debug_tracker->slots || !debug_tracker->bucket_count || !ptr) return;

	uint32_t buckets = debug_tracker->bucket_count;
	uint32_t bucket = ptr_hash(ptr, buckets);

	for (uint32_t attempt = 0; attempt < buckets; attempt++) {
		uint32_t idx = (bucket + attempt) % buckets;
		if (debug_tracker->slots[idx].alloc_id == DEBUG_TRACKER_INVALID)
			return;
		if (debug_tracker->slots[idx].ptr == ptr) {
			debug_tracker_delete_at(debug_tracker, idx);
			debug_tracker->entry_count--;
			return;
		}
	}
}

void debug_tracker_dump(void) {
	if (!debug_tracker || !debug_tracker->slots) return;

	int leaked = 0;
	debug_log_raw("\n--- Allocation Leak Report ---\n");

	for (uint32_t i = 0; i < debug_tracker->bucket_count; i++) {
		if (debug_tracker->slots[i].alloc_id == DEBUG_TRACKER_INVALID)
			continue;

		leaked++;
		debug_tracker_slot_t *s = &debug_tracker->slots[i];

		debug_log_write(RC_DBG_WARN, s->file, s->line,
		                "LEAK #%u: %p  tag=%d  size=%s",
		                s->alloc_id, s->ptr, s->tag,
		                mem_format_size(s->size));
	}

	debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
	                "Leak report: %d block(s) still allocated.", leaked);
}

void ramcast_debug_track_alloc(void *ptr, size_t size, int tag,
                               const char *file, int line)
{
	if (!(ramcast_dbg_flags & RAMCAST_DBG_TRACK)) return;
	debug_tracker_add(ptr, size, tag, file, line);
}

void ramcast_debug_track_free(void *ptr) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_TRACK)) return;
	debug_tracker_remove(ptr);
}

void ramcast_debug_track_resize(void *ptr, size_t size) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_TRACK)) return;
	if (!debug_tracker || !debug_tracker->slots ||
	    !debug_tracker->bucket_count || !ptr)
		return;

	uint32_t buckets = debug_tracker->bucket_count;
	uint32_t bucket = ptr_hash(ptr, buckets);
	for (uint32_t attempt = 0; attempt < buckets; attempt++) {
		uint32_t idx = (bucket + attempt) % buckets;
		if (debug_tracker->slots[idx].alloc_id == DEBUG_TRACKER_INVALID)
			return;
		if (debug_tracker->slots[idx].ptr == ptr) {
			debug_tracker->slots[idx].size = size;
			return;
		}
	}
}

void ramcast_debug_leak_dump(void) {
	debug_tracker_dump();
}
