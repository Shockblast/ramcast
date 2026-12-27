#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

void Mem_DebugSnapshot(const char *path)
{
	if (!path)
		return;

	FILE *fp = fopen(path, "wb");
	if (!fp) {
		debug_log_write(RC_DBG_ERROR, __FILE__, __LINE__,
		                "Cannot open snapshot file: %s", path);
		return;
	}

	debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
	                "Writing snapshot to %s ...", path);

	int locked = 0;
	if (ramcast_pool) {
		RAMCAST_LOCK();
		locked = 1;
	}

	enum {
		SNAP_POOL     = 1,
		SNAP_INTERNAL = 2,
		SNAP_ISLANDS  = 3,
		SNAP_BUFFERS  = 4,
		SNAP_MANAGED  = 5,
	};

	char magic[4] = { 'R', 'C', 'M', 'P' };
	uint32_t version = 1;
	uint32_t section_count = 5;
	uint32_t header_sz = 16;

	fwrite(magic, 1, 4, fp);
	fwrite(&version, sizeof(version), 1, fp);
	fwrite(&section_count, sizeof(section_count), 1, fp);
	fwrite(&header_sz, sizeof(header_sz), 1, fp);

	uint32_t type, size_u32;

	/* Section 1: User Pool header info */
	type = SNAP_POOL;
	size_u32 = 16;
	fwrite(&type, sizeof(type), 1, fp);
	fwrite(&size_u32, sizeof(size_u32), 1, fp);
	{
		uint64_t base = (uint64_t)(uintptr_t)ramcast_pool;
		uint64_t total = ramcast_pool_total;
		fwrite(&base, sizeof(base), 1, fp);
		fwrite(&total, sizeof(total), 1, fp);
	}

	/* Section 2: Internal Island info */
	type = SNAP_INTERNAL;
	size_u32 = 16;
	fwrite(&type, sizeof(type), 1, fp);
	fwrite(&size_u32, sizeof(size_u32), 1, fp);
	{
		uint64_t base = (uint64_t)(uintptr_t)ramcast_internal_base;
		uint64_t used = ramcast_internal_used;
		fwrite(&base, sizeof(base), 1, fp);
		fwrite(&used, sizeof(used), 1, fp);
	}

	/* Section 3: Islands chain */
	type = SNAP_ISLANDS;
	{
		uint32_t count = 0;
		struct ramcast_island_s *isl = ramcast_island_head;
		while (isl) { count++; isl = isl->next; }

		uint32_t rec_sz = 32 + 8 + 8 + 8 + 4 + 4 + 4 + 4 + 4 + 4;
		size_u32 = 4 + count * rec_sz;

		fwrite(&type, sizeof(type), 1, fp);
		fwrite(&size_u32, sizeof(size_u32), 1, fp);
		fwrite(&count, sizeof(count), 1, fp);

		isl = ramcast_island_head;
		while (isl) {
			uint64_t tmp64;
			uint32_t tmp32;

			fwrite(isl->name, 32, 1, fp);
			tmp64 = (uint64_t)(uintptr_t)isl->base;
			fwrite(&tmp64, sizeof(tmp64), 1, fp);
			tmp64 = isl->size;  fwrite(&tmp64, sizeof(tmp64), 1, fp);
			tmp64 = isl->used + (isl->size - isl->high);
			fwrite(&tmp64, sizeof(tmp64), 1, fp);

			tmp32 = (uint32_t)isl->tag;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);
			tmp32 = (uint32_t)isl->strategy;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);
			tmp32 = (uint32_t)isl->type;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);
			tmp32 = isl->epoch;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);
			tmp32 = (uint32_t)isl->buffer_mode;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);
			tmp32 = (uint32_t)isl->locked;
			fwrite(&tmp32, sizeof(tmp32), 1, fp);

			isl = isl->next;
		}
	}

	/* Section 4: Buffers summary */
	type = SNAP_BUFFERS;
	{
		uint32_t count = 0;
		struct ramcast_island_s *isl = ramcast_island_head;
		while (isl) {
			if (isl->buffer_mode) {
				ramcast_buffer_t buf = Mem_BufferFirst(isl);
				while (buf) { count++; buf = Mem_BufferNext(buf); }
			}
			isl = isl->next;
		}

		uint32_t rec_sz = 32 + 8 + 8 + 8 + 4 + 4 + 4;
		size_u32 = 4 + count * rec_sz;

		fwrite(&type, sizeof(type), 1, fp);
		fwrite(&size_u32, sizeof(size_u32), 1, fp);
		fwrite(&count, sizeof(count), 1, fp);

		isl = ramcast_island_head;
		while (isl) {
			if (isl->buffer_mode) {
				ramcast_buffer_t buf = Mem_BufferFirst(isl);
				while (buf) {
					uint64_t tmp64;
					uint32_t tmp32;

					fwrite(buf->name, 32, 1, fp);
					tmp64 = (uint64_t)(uintptr_t)buf->data;
					fwrite(&tmp64, sizeof(tmp64), 1, fp);
					tmp64 = buf->size;
					fwrite(&tmp64, sizeof(tmp64), 1, fp);
					tmp64 = buf->capacity;
					fwrite(&tmp64, sizeof(tmp64), 1, fp);
					tmp32 = (uint32_t)buf->tag;
					fwrite(&tmp32, sizeof(tmp32), 1, fp);
					tmp32 = buf->epoch;
					fwrite(&tmp32, sizeof(tmp32), 1, fp);
					tmp32 = (uint32_t)buf->type;
					fwrite(&tmp32, sizeof(tmp32), 1, fp);

					buf = Mem_BufferNext(buf);
				}
			}
			isl = isl->next;
		}
	}

	/* Section 5: Managed heap info */
	type = SNAP_MANAGED;
	size_u32 = 16;
	fwrite(&type, sizeof(type), 1, fp);
	fwrite(&size_u32, sizeof(size_u32), 1, fp);
	{
		uint64_t head = (uint64_t)(uintptr_t)ramcast_fast_head;
		uint64_t end  = (uint64_t)(uintptr_t)ramcast_managed_heap_end;
		fwrite(&head, sizeof(head), 1, fp);
		fwrite(&end, sizeof(end), 1, fp);
	}

	if (locked)
		RAMCAST_UNLOCK();
	fclose(fp);

	debug_log_write(RC_DBG_INFO, __FILE__, __LINE__,
	                "Snapshot written: %s", path);
}
