#include <stddef.h>
#include <stdint.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

void debug_crash_write(const char *trigger) {
	char label[128];
	snprintf(label, sizeof(label), "CRASH DUMP (%s)", trigger);

	int locked = 0;
	if (ramcast_pool) {
		RAMCAST_LOCK();
		locked = 1;
	}

	debug_log_raw("\n========================================\n");
	debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
	                "=== %s ===", label);
	debug_log_raw("========================================\n");

	if (ramcast_pool) {
		const char *fmt = ramcast_format_size(ramcast_pool_total);
		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "Pool: %p  total=%s  stack_margin=%s",
		                (void *)ramcast_pool, fmt,
		                ramcast_format_size(ramcast_stack_margin));

		size_t floor_offset = (size_t)(ramcast_current_floor - ramcast_pool);
		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "Floor used: %s (%zu/%zu bytes)",
		                ramcast_format_size(floor_offset),
		                floor_offset, ramcast_pool_total);
	} else {
		debug_log_write(RC_DBG_WARN, __FILE__, __LINE__,
		                "Memory pool NOT initialized.");
	}

	if (ramcast_island_head) {
		struct ramcast_island_s *isl = ramcast_island_head;
		debug_log_raw("\n--- Islands ---\n");

		while (isl) {
			if (isl->magic != RAMCAST_ISLAND_MAGIC) {
				debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
				                "ISLAND %p  CORRUPT MAGIC", (void *)isl);
				break;
			}

			const char *used = ramcast_format_size(isl->used);
			const char *cap  = ramcast_format_size(isl->size);
			debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
			                "  %-16s  [%c] tag=%-5d used=%-10s cap=%-10s  base=%p",
			                isl->name[0] ? isl->name : "NONAME",
			                isl->type == RAMCAST_ISL_STATIC ? 'S' : 'T',
			                isl->tag, used, cap, (void *)isl->base);

			if (isl->strategy == RAMCAST_STRATEGY_MANAGED
			    && isl->tag == RC_TAG_NONE) {
				debug_log_raw("      (managed heap details below)\n");
			}

			isl = isl->next;
		}
	} else {
		debug_log_write(RC_DBG_WARN, __FILE__, __LINE__,
		                "No islands created.");
	}

	if (ramcast_fast_head) {
		debug_log_raw("\n--- Managed Heap Summary ---\n");

		MemStats st;
		Mem_GetStats(&st);

		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "  Managed used  = %s", ramcast_format_size(st.managed_used));
		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "  Managed free  = %s", ramcast_format_size(st.managed_free));

		if (st.fragmentation_score >= 0) {
			debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
			                "  Fragmentation = %d/100", st.fragmentation_score);
		}

		int free_blocks = 0, used_blocks = 0;
		ramcast_block_t *blk = ramcast_fast_head;
		while (blk) {
			if (blk->free == 1) free_blocks++; else used_blocks++;
			blk = blk->next;
		}
		debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
		                "  Blocks: %d free, %d used", free_blocks, used_blocks);
	} else {
		debug_log_write(RC_DBG_WARN, __FILE__, __LINE__,
		                "Managed heap NOT initialized.");
	}

	debug_log_raw("========================================\n\n");
	if (locked)
		RAMCAST_UNLOCK();
}

void ramcast_debug_crash_dump(const char *trigger) {
	debug_crash_write(trigger);
}
