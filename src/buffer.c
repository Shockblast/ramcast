#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

static ramcast_buffer_t dynamic_buffers_head = NULL;

static size_t buf_header_size(void)
{
	return RAMCAST_ALIGN_32(sizeof(struct ramcast_buffer_s));
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island,
	const char *name, size_t size, int tag)
{
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(&(MemConfig){0});

	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !name || size == 0)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	if (RAMCAST_UNLIKELY(island->locked)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	size_t header_sz = buf_header_size();
	size_t capacity = RAMCAST_ALIGN_32(size);
	size_t total = header_sz + capacity;

	if (RAMCAST_UNLIKELY(island->used + total > island->size)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	if (!island->buffer_mode)
		island->buffer_mode = 1;

	ramcast_buffer_t buf = (ramcast_buffer_t)(island->base + island->used);
	memset(buf, 0, header_sz);

	buf->data = island->base + island->used + header_sz;
	buf->size = size;
	buf->capacity = capacity;
	buf->tag = tag;
	buf->next = NULL;
	buf->epoch = island->epoch;
	buf->type = RAMCAST_BUF_STATIC;
	buf->island = island;
	buf->magic = RAMCAST_BUFFER_MAGIC;

	if (name)
		snprintf(buf->name, sizeof(buf->name), "%s", name);

	island->used += total;

	ramcast_debug_fill_init(buf->data, buf->size);
	ramcast_debug_canary_set(buf->data, buf->size);
	ramcast_debug_track_alloc(buf->data, buf->capacity, tag, __FILE__, __LINE__);

	RAMCAST_UNLOCK();
	return buf;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferCreateDynamic(const char *name,
	size_t initial_size, size_t max_size, int tag)
{
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(&(MemConfig){0});

	if (RAMCAST_UNLIKELY(!name || initial_size == 0))
		return NULL;

	ramcast_buffer_t buf = (ramcast_buffer_t)ramcast_internal_alloc(
		sizeof(struct ramcast_buffer_s), 32);
	if (RAMCAST_UNLIKELY(!buf))
		return NULL;

	memset(buf, 0, sizeof(*buf));

	buf->data = Mem_AllocTagged(initial_size, tag);
	if (RAMCAST_UNLIKELY(!buf->data))
		return NULL;

	buf->size = initial_size;
	buf->capacity = initial_size;
	buf->max_size = max_size;
	buf->tag = tag;
	buf->next = dynamic_buffers_head;
	buf->epoch = 0;
	buf->type = RAMCAST_BUF_DYNAMIC;
	buf->island = NULL;
	buf->magic = RAMCAST_BUFFER_MAGIC;

	if (name)
		snprintf(buf->name, sizeof(buf->name), "%s", name);

	dynamic_buffers_head = buf;

	ramcast_debug_fill_init(buf->data, buf->size);
	ramcast_debug_canary_set(buf->data, buf->size);
	ramcast_debug_track_alloc(buf->data, buf->capacity, tag, __FILE__, __LINE__);

	return buf;
}

RAMCAST_ATTR_HOT void *Mem_BufferData(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return NULL;
	return buf->data;
}

RAMCAST_ATTR_HOT const char *Mem_BufferName(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return NULL;
	return buf->name;
}

RAMCAST_ATTR_HOT size_t Mem_BufferSize(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return 0;
	return buf->size;
}

RAMCAST_ATTR_HOT size_t Mem_BufferCapacity(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return 0;
	return buf->capacity;
}

RAMCAST_ATTR_HOT int Mem_BufferTag(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return RAMCAST_TAG_NONE;
	return buf->tag;
}

RAMCAST_ATTR_HOT ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return RAMCAST_BUF_STATIC;
	return buf->type;
}

RAMCAST_ATTR_HOT ramcast_island_t Mem_BufferIsland(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return NULL;
	return buf->island;
}

RAMCAST_ATTR_HOT void Mem_BufferLoad(ramcast_buffer_t buf,
	const void *data, size_t size)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC || !data))
		return;

	if (RAMCAST_UNLIKELY(size > buf->size))
		size = buf->size;

	ramcast_mem_copy_fast(buf->data, data, size);
}

RAMCAST_ATTR_HOT void Mem_BufferZero(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return;

	ramcast_mem_zero_fast(buf->data, buf->size);
}

RAMCAST_ATTR_HOT void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return;

	ramcast_mem_set_fast(buf->data, val, buf->size);
}

RAMCAST_ATTR_HOT int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC ||
	    new_size == 0))
		return -1;

	if (buf->type == RAMCAST_BUF_DYNAMIC) {
		if (buf->max_size && new_size > buf->max_size)
			return -1;

		void *new_data = Mem_Realloc(buf->data, new_size);
		if (!new_data)
			return -1;

		buf->data = (uint8_t *)new_data;
		buf->size = new_size;
		buf->capacity = new_size;
		return 0;
	}

	if (RAMCAST_UNLIKELY(!buf->island || buf->island->magic != RAMCAST_ISLAND_MAGIC))
		return -1;

	if (new_size > buf->capacity) {
		/* Only allow grow if this is the last buffer (ends at bump pointer) */
		size_t header_sz = buf_header_size();
		uint8_t *buf_end = (uint8_t *)buf + header_sz + buf->capacity;

		if (buf_end != buf->island->base + buf->island->used)
			return -1;
		size_t new_capacity = RAMCAST_ALIGN_32(new_size);
		size_t diff = new_capacity - buf->capacity;

		if (buf->island->used + diff > buf->island->size)
			return -1;

		buf->island->used += diff;
		buf->capacity = new_capacity;
		buf->size = new_size;
	} else {
		buf->size = new_size;
	}

	return 0;
}

RAMCAST_ATTR_HOT void Mem_BufferDestroy(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return;

	if (buf->type == RAMCAST_BUF_STATIC) {
		RAMCAST_LOCK();

		if (RAMCAST_UNLIKELY(buf->island->locked)) {
			RAMCAST_UNLOCK();
			return;
		}

		ramcast_debug_canary_verify(buf->data, buf->size);

		{
			/* Pop-last: reclaim space if this buffer ends at bump pointer */
			size_t header_sz = buf_header_size();
			uint8_t *buf_end = (uint8_t *)buf + header_sz + buf->capacity;

			if (buf_end == buf->island->base + buf->island->used) {
				buf->island->used -= header_sz + buf->capacity;
				if (buf->island->used == 0)
					buf->island->buffer_mode = 0;
			}
		}

		ramcast_debug_fill_dead(buf->data, buf->capacity);
		ramcast_debug_track_free(buf->data);

		buf->magic = 0;

		RAMCAST_UNLOCK();
	} else {
		ramcast_debug_canary_verify(buf->data, buf->size);
		ramcast_debug_fill_dead(buf->data, buf->capacity);
		ramcast_debug_track_free(buf->data);

		/* DYNAMIC data lives in the managed heap (island == NULL
		 * by design). Free it and unlink the header from the
		 * dynamic list. The header itself lives in the Internal
		 * Island (bump) and is not reclaimed: fixed ~96B cost
		 * per CreateDynamic, invalidate via magic. */
		if (buf->data) {
			Mem_Free(buf->data);
			buf->data = NULL;
		}

		RAMCAST_LOCK();
		ramcast_buffer_t *link = &dynamic_buffers_head;
		while (*link) {
			if (*link == buf) {
				*link = buf->next;
				break;
			}
			link = &(*link)->next;
		}
		buf->next = NULL;
		RAMCAST_UNLOCK();

		buf->magic = 0;
	}
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island)
{
	RAMCAST_LOCK();

	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !island->buffer_mode || island->used == 0)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	ramcast_buffer_t buf = (ramcast_buffer_t)island->base;

	if (buf->magic == RAMCAST_BUFFER_MAGIC && buf->epoch == island->epoch) {
		RAMCAST_UNLOCK();
		return buf;
	}

	RAMCAST_UNLOCK();
	return NULL;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf || buf->magic != RAMCAST_BUFFER_MAGIC))
		return NULL;

	RAMCAST_LOCK();

	if (buf->island && buf->island->magic == RAMCAST_ISLAND_MAGIC) {
		size_t header_sz = buf_header_size();
		uint8_t *ptr = (uint8_t *)buf + header_sz + buf->capacity;
		uint8_t *end = buf->island->base + buf->island->used;

		while (ptr < end) {
			ramcast_buffer_t next = (ramcast_buffer_t)ptr;

			if ((uint8_t *)next + header_sz > end)
				break;

			if (next->magic == RAMCAST_BUFFER_MAGIC &&
			    next->epoch == buf->island->epoch) {
				RAMCAST_UNLOCK();
				return next;
			}

			ptr += 32;
		}
	}

	RAMCAST_UNLOCK();
	return NULL;
}

RAMCAST_ATTR_HOT int Mem_BufferCount(ramcast_island_t island)
{
	int count = 0;
	ramcast_buffer_t buf = Mem_BufferFirst(island);
	while (buf) {
		count++;
		buf = Mem_BufferNext(buf);
	}
	return count;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferFind(ramcast_island_t island,
	const char *name)
{
	if (RAMCAST_UNLIKELY(!name))
		return NULL;

	ramcast_buffer_t buf = Mem_BufferFirst(island);
	while (buf) {
		if (buf->name[0] && strncmp(buf->name, name,
			RAMCAST_BUFFER_NAME_LEN) == 0)
			return buf;
		buf = Mem_BufferNext(buf);
	}
	return NULL;
}

void Mem_IslandLock(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return;
	island->locked = 1;
}

void Mem_IslandUnlock(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return;
	island->locked = 0;
}

void Mem_DumpBuffers(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || !island->buffer_mode))
		return;

	ramcast_buffer_t buf = Mem_BufferFirst(island);
	while (buf) {
		RAMCAST_LOG("  [BUF] '%-32s' tag=%d type=%s size=%s cap=%s\n",
			buf->name, buf->tag,
			buf->type == RAMCAST_BUF_STATIC ? "STATIC" : "DYNAMIC",
			mem_format_size(buf->size),
			mem_format_size(buf->capacity));
		buf = Mem_BufferNext(buf);
	}
}

void Mem_DumpAllBuffers(void)
{
	struct ramcast_island_s *isl = ramcast_island_head;
	while (isl) {
		if (isl->buffer_mode) {
			RAMCAST_LOG("Island '%s' buffers:\n", isl->name);
			Mem_DumpBuffers(isl);
		}
		isl = isl->next;
	}

	ramcast_buffer_t buf = dynamic_buffers_head;
	if (buf)
		RAMCAST_LOG("DYNAMIC buffers:\n");
	while (buf) {
		if (buf->magic == RAMCAST_BUFFER_MAGIC) {
			RAMCAST_LOG("  [BUF] '%-32s' tag=%d type=DYNAMIC "
				"size=%s max=%s\n",
				buf->name, buf->tag,
				mem_format_size(buf->size),
				buf->max_size ? mem_format_size(buf->max_size)
				              : "unlimited");
		}
		buf = buf->next;
	}
}
