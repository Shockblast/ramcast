#include <stdlib.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

debug_tracker_t *debug_tracker = NULL;

int        debug_log_level    = RC_DBG_WARN;
uint32_t   debug_log_output   = RC_DBG_OUT_SERIAL;
const char *debug_log_filepath = NULL;

void (*debug_log_callback)(int level, const char *msg) = NULL;

void Mem_SetDebugLevel(int level) {
	if (level < RC_DBG_NONE) level = RC_DBG_NONE;
	if (level > RC_DBG_TRACE) level = RC_DBG_TRACE;
	debug_log_level = level;
}

void Mem_SetDebugOutput(uint32_t flags) {
	debug_log_output = flags;
}

void Mem_SetDebugFile(const char *path) {
	debug_log_filepath = path;
}

void Mem_SetDebugCallback(void (*fn)(int level, const char *msg)) {
	debug_log_callback = fn;
}

void Mem_DebugCheck(void) {
	debug_log_raw("\n-- Mem_DebugCheck: full heap integrity --\n");
	Mem_Check("Mem_DebugCheck");
	debug_log_raw("-- Mem_DebugCheck: passed --\n");
}

void Mem_DebugLeakReport(void) {
	int locked = 0;
	if (ramcast_pool) {
		RAMCAST_LOCK();
		locked = 1;
	}
	if (!debug_tracker || !debug_tracker->slots || !debug_tracker->bucket_count) {
		debug_log_raw("Leak tracking DISABLED (tracker unavailable; "
		              "rebuild with RAMCAST_INTERNAL_KB=512).\n");
	} else if (debug_tracker->entry_count > 0) {
		debug_tracker_dump();
	} else {
		debug_log_raw("No leaks detected (tracker empty).\n");
	}
	if (locked)
		RAMCAST_UNLOCK();
}

void Mem_DebugCanaryReport(void) {
	debug_canary_report_all();
}

void Mem_DebugCrashDump(void) {
	debug_crash_write("Mem_DebugCrashDump");
}

void ramcast_debug_lifecycle_init(void) {
	if (ramcast_dbg_flags) return;

	ramcast_dbg_flags = RAMCAST_DBG_CANARY | RAMCAST_DBG_FILL
	                  | RAMCAST_DBG_TRACK | RAMCAST_DBG_LOGGING;

	debug_tracker_init();

#if defined(PLATFORM_LINUX)
	/* Automatic leak dump at exit (idempotent: the shutdown hook
	 * nulls the tracker). On Dreamcast there is no equivalent exit
	 * path; call ramcast_debug_lifecycle_shutdown() explicitly. */
	atexit(ramcast_debug_lifecycle_shutdown);
#endif

	debug_log_raw("\n=== libramcast_debug: enabled ===\n");
	if (debug_tracker)
		debug_log_raw("   canary  + guard  + fill  + track  + logging\n\n");
	else
		debug_log_raw("   canary  + guard  + fill  + logging  (leak tracker DISABLED)\n\n");
}

void ramcast_debug_lifecycle_shutdown(void) {
	if (!debug_tracker) return;

	int locked = 0;
	if (ramcast_pool) {
		RAMCAST_LOCK();
		locked = 1;
	}
	debug_log_raw("\n=== libramcast_debug: shutdown ===\n");

	if (debug_tracker->entry_count > 0) {
		debug_tracker_dump();
	}

	debug_tracker_destroy();
	debug_log_close();
	if (locked)
		RAMCAST_UNLOCK();
}
