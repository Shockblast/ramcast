#include <stdint.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include <ramcast/internal/ipc_proto.h>
#include "debug_internal.h"

static RAMCAST_INLINE uint32_t ptr_hash(void *ptr) {
	uintptr_t v = (uintptr_t)ptr;
	v = (v >> 5) ^ (v << 17);
	v = v * 0x9E3779B9u;
	return v % DEBUG_TRACKER_BUCKETS;
}

void debug_tracker_init(void) {
	if (debug_tracker) return;
	debug_tracker = (debug_tracker_t *)ramcast_internal_alloc(
		sizeof(*debug_tracker), 32);
	if (!debug_tracker) {
		debug_log_raw("[FATAL] debug_tracker_init: out of internal memory\n");
		return;
	}

	memset(debug_tracker, 0, sizeof(*debug_tracker));

	for (int i = 0; i < DEBUG_TRACKER_BUCKETS; i++) {
		debug_tracker->slots[i].alloc_id = DEBUG_TRACKER_INVALID;
	}
}

void debug_tracker_destroy(void) {
	if (!debug_tracker) return;
	debug_tracker = NULL;
}

void debug_tracker_add(void *ptr, size_t size, int tag,
                       const char *file, int line)
{
	if (!debug_tracker) return;
	if (!ptr) return;

	uint32_t bucket = ptr_hash(ptr);

	for (int attempt = 0; attempt < DEBUG_TRACKER_BUCKETS; attempt++) {
		uint32_t idx = (bucket + attempt) % DEBUG_TRACKER_BUCKETS;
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
	                "Tracker table full (%d entries). Allocation %p not tracked.",
	                DEBUG_TRACKER_BUCKETS, ptr);
}

void debug_tracker_remove(void *ptr) {
	if (!debug_tracker || !ptr) return;

	uint32_t bucket = ptr_hash(ptr);

	for (int attempt = 0; attempt < DEBUG_TRACKER_BUCKETS; attempt++) {
		uint32_t idx = (bucket + attempt) % DEBUG_TRACKER_BUCKETS;
		if (debug_tracker->slots[idx].ptr == ptr
		    && debug_tracker->slots[idx].alloc_id != DEBUG_TRACKER_INVALID) {
			debug_tracker->slots[idx].ptr = NULL;
			debug_tracker->slots[idx].alloc_id = DEBUG_TRACKER_INVALID;
			debug_tracker->entry_count--;
			return;
		}
	}
}

void debug_tracker_dump(void) {
	if (!debug_tracker) return;

	int leaked = 0;
	debug_log_raw("\n--- Allocation Leak Report ---\n");

	for (int i = 0; i < DEBUG_TRACKER_BUCKETS; i++) {
		if (debug_tracker->slots[i].alloc_id == DEBUG_TRACKER_INVALID)
			continue;

		leaked++;
		debug_tracker_slot_t *s = &debug_tracker->slots[i];

		char size_buf[32];
		if (s->size >= RAMCAST_MB(1))
			snprintf(size_buf, sizeof(size_buf), "%.2f MB",
			         s->size / (double)RAMCAST_MB(1));
		else if (s->size >= 1024)
			snprintf(size_buf, sizeof(size_buf), "%.2f KB",
			         s->size / 1024.0);
		else
			snprintf(size_buf, sizeof(size_buf), "%zu B", s->size);

		debug_log_write(RC_DBG_WARN, s->file, s->line,
		                "LEAK #%u: %p  tag=%d  size=%s",
		                s->alloc_id, s->ptr, s->tag, size_buf);
	}

	debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
	                "Leak report: %d block(s) still allocated.", leaked);
}

void ramcast_debug_track_alloc(void *ptr, size_t size, int tag,
                               const char *file, int line)
{
	if (!(ramcast_dbg_flags & RAMCAST_DBG_TRACK)) return;
	debug_tracker_add(ptr, size, tag, file, line);
	ramcast_debug_ipc_event(RC_IPC_EV_ALLOC, (uint64_t)(uintptr_t)ptr,
	                        size, tag, file, line);
}

void ramcast_debug_track_free(void *ptr) {
	if (!(ramcast_dbg_flags & RAMCAST_DBG_TRACK)) return;
	debug_tracker_remove(ptr);
	ramcast_debug_ipc_event(RC_IPC_EV_FREE, (uint64_t)(uintptr_t)ptr,
	                        0, 0, NULL, 0);
}

void ramcast_debug_leak_dump(void) {
	debug_tracker_dump();
}
