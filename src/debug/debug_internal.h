#ifndef RAMCAST_DEBUG_INTERNAL_H
#define RAMCAST_DEBUG_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include <arch/arch.h>
#include <kos/dbgio.h>
#endif

#define DEBUG_TRACKER_BUCKETS 8192
#define DEBUG_TRACKER_INVALID 0xFFFFFFFF

typedef struct {
	void        *ptr;
	size_t       size;
	int          tag;
	uint32_t     alloc_id;
	const char  *file;
	int          line;
} debug_tracker_slot_t;

/* The slot table is allocated separately with a bucket count adapted
 * to the carved Internal Island size (see track.c): with the default
 * 16-32 KB internal island 8192 buckets cannot fit, and the tracker
 * used to disable itself silently while leak reports claimed
 * "no leaks". bucket_count == 0 means tracking is unavailable. */
typedef struct {
	debug_tracker_slot_t *slots;
	uint32_t              bucket_count;
	uint32_t              alloc_counter;
	int                   entry_count;
} debug_tracker_t;

extern debug_tracker_t *debug_tracker;

void debug_tracker_init(void);
void debug_tracker_destroy(void);
void debug_tracker_add(void *ptr, size_t size, int tag,
                       const char *file, int line);
void debug_tracker_remove(void *ptr);
void debug_tracker_dump(void);

extern int          debug_log_level;
extern uint32_t     debug_log_output;
extern const char  *debug_log_filepath;
extern void       (*debug_log_callback)(int level, const char *msg);

void debug_log_write(int level, const char *file, int line,
                     const char *fmt, ...);
void debug_log_raw(const char *msg);

void debug_canary_write(void *data, size_t alloc_size);
int  debug_canary_check(const void *data, size_t alloc_size);
void debug_canary_report_all(void);

void debug_fill_pattern(void *ptr, size_t size, uint8_t byte);
void debug_crash_write(const char *trigger);

int debug_guard_log_verify(const uint32_t *addr, size_t count,
                           const char *island, const char *side);

#endif /* RAMCAST_DEBUG_INTERNAL_H */
