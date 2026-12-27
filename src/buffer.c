#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

static ramcast_buffer_t dynamic_buffers_head = NULL;
/* Destroyed DYNAMIC headers are recycled here instead of being lost
 * forever in the bump-allocated Internal Island. */
static ramcast_buffer_t dynamic_free_head = NULL;

static size_t buf_header_size(void)
{
	return RAMCAST_ALIGN_32(sizeof(struct ramcast_buffer_s));
}

/* Extra tail space reserved for the debug canary so it never sits
 * inside the user payload. */
static size_t buf_canary_space(void)
{
	return (ramcast_dbg_flags & RAMCAST_DBG_CANARY) ? RAMCAST_CANARY_SIZE : 0;
}

/* A handle is usable only while its magic matches and, for STATIC buffers,
 * its epoch matches the island's current epoch. After a Clear/Erase/Release
 * the island epoch advances and stale handles must fail every accessor (not
 * just enumeration). */
static int buf_valid(ramcast_buffer_t buf)
{
	if (!buf || buf->magic != RAMCAST_BUFFER_MAGIC)
		return 0;
	if (buf->type == RAMCAST_BUF_STATIC) {
		if (!buf->island || buf->island->magic != RAMCAST_ISLAND_MAGIC)
			return 0;
		if (buf->epoch != buf->island->epoch)
			return 0;
	} else if (buf->type != RAMCAST_BUF_DYNAMIC) {
		return 0;
	}
	return 1;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferCreate(ramcast_island_t island,
	const char *name, size_t size, int tag)
{
	/* Auto-init before locking (Mem_Init initializes the Linux mutex). */
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(&(MemConfig){0});
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!ramcast_pool)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !name || size == 0)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	if (RAMCAST_UNLIKELY(island->locked)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	if (RAMCAST_UNLIKELY(size > (size_t)-1 - buf_canary_space() - 31)) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	size_t header_sz = buf_header_size();
	size_t capacity = RAMCAST_ALIGN_32(size + buf_canary_space());
	size_t total = header_sz + capacity;

	if (RAMCAST_UNLIKELY(island->used > island->high ||
	                     total > island->high - island->used)) {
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

	/* Append to the island's buffer list in creation order. Keeping an
	 * explicit list keeps First/Next/Find working even after raw island
	 * allocations or destroying the first buffer. */
	if (!island->buffer_head) {
		island->buffer_head = buf;
		island->buffer_tail = buf;
	} else {
		island->buffer_tail->next = buf;
		island->buffer_tail = buf;
	}

	island->used += total;

	ramcast_debug_fill_init(buf->data, buf->size);
	/* Canary lives at capacity-4, in the reserved tail space. */
	ramcast_debug_canary_set(buf->data, buf->capacity);
	ramcast_debug_track_alloc(buf->data,
		buf->capacity - buf_canary_space(), tag, __FILE__, __LINE__);

	RAMCAST_UNLOCK();
	return buf;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferCreateDynamic(const char *name,
	size_t initial_size, size_t max_size, int tag)
{
	if (RAMCAST_UNLIKELY(!ramcast_pool)) Mem_Init(&(MemConfig){0});

	if (RAMCAST_UNLIKELY(!name || initial_size == 0))
		return NULL;

	/* Pop a recycled header if one is available. */
	RAMCAST_LOCK();
	ramcast_buffer_t buf = dynamic_free_head;
	if (buf) dynamic_free_head = buf->next;
	RAMCAST_UNLOCK();

	if (!buf)
		buf = (ramcast_buffer_t)ramcast_internal_alloc(
			sizeof(struct ramcast_buffer_s), 32);
	if (RAMCAST_UNLIKELY(!buf))
		return NULL;

	memset(buf, 0, sizeof(*buf));

	/* DYNAMIC data must live on the managed heap even if `tag` also
	 * names an island (Mem_AllocTagged would route to the island, which
	 * cannot be reallocated or freed per block). The managed allocator
	 * applies fill/canary/tracking to the data block. */
	buf->data = ramcast_managed_alloc(initial_size, tag);
	if (RAMCAST_UNLIKELY(!buf->data)) {
		/* Recycle the header instead of losing it in the bump pool. */
		RAMCAST_LOCK();
		buf->next = dynamic_free_head;
		dynamic_free_head = buf;
		RAMCAST_UNLOCK();
		return NULL;
	}

	buf->size = initial_size;
	buf->capacity = initial_size;
	buf->max_size = max_size;
	buf->tag = tag;
	buf->epoch = 0;
	buf->type = RAMCAST_BUF_DYNAMIC;
	buf->island = NULL;
	buf->magic = RAMCAST_BUFFER_MAGIC;

	if (name)
		snprintf(buf->name, sizeof(buf->name), "%s", name);

	RAMCAST_LOCK();
	buf->next = dynamic_buffers_head;
	dynamic_buffers_head = buf;
	RAMCAST_UNLOCK();

	return buf;
}

RAMCAST_ATTR_HOT void *Mem_BufferData(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return NULL;
	return buf->data;
}

RAMCAST_ATTR_HOT const char *Mem_BufferName(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return NULL;
	return buf->name;
}

RAMCAST_ATTR_HOT size_t Mem_BufferSize(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return 0;
	return buf->size;
}

RAMCAST_ATTR_HOT size_t Mem_BufferCapacity(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return 0;
	if (buf->type == RAMCAST_BUF_STATIC)
		return buf->capacity - buf_canary_space();
	return buf->capacity;
}

RAMCAST_ATTR_HOT int Mem_BufferTag(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return RAMCAST_TAG_NONE;
	return buf->tag;
}

RAMCAST_ATTR_HOT ramcast_buf_type_t Mem_BufferType(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return RAMCAST_BUF_STATIC;
	return buf->type;
}

RAMCAST_ATTR_HOT ramcast_island_t Mem_BufferIsland(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return NULL;
	return buf->island;
}

RAMCAST_ATTR_HOT void Mem_BufferLoad(ramcast_buffer_t buf,
	const void *data, size_t size)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf) || !data))
		return;

	if (RAMCAST_UNLIKELY(size > buf->size))
		size = buf->size;

	ramcast_mem_copy_fast(buf->data, data, size);
}

RAMCAST_ATTR_HOT void Mem_BufferZero(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return;

	ramcast_mem_zero_fast(buf->data, buf->size);
}

RAMCAST_ATTR_HOT void Mem_BufferFill(ramcast_buffer_t buf, uint8_t val)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return;

	ramcast_mem_set_fast(buf->data, val, buf->size);
}

RAMCAST_ATTR_HOT int Mem_BufferResize(ramcast_buffer_t buf, size_t new_size)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf) || new_size == 0))
		return -1;

	RAMCAST_LOCK();

	if (buf->type == RAMCAST_BUF_DYNAMIC) {
		if (buf->max_size && new_size > buf->max_size) {
			RAMCAST_UNLOCK();
			return -1;
		}

		void *new_data = Mem_Realloc(buf->data, new_size);
		if (!new_data) {
			RAMCAST_UNLOCK();
			return -1;
		}

		buf->data = (uint8_t *)new_data;
		buf->size = new_size;
		buf->capacity = new_size;
		RAMCAST_UNLOCK();
		return 0;
	}

	if (RAMCAST_UNLIKELY(!buf->island || buf->island->magic != RAMCAST_ISLAND_MAGIC ||
	                     buf->epoch != buf->island->epoch)) {
		RAMCAST_UNLOCK();
		return -1;
	}

	/* A locked island blocks structural changes, including resize. */
	if (RAMCAST_UNLIKELY(buf->island->locked)) {
		RAMCAST_UNLOCK();
		return -1;
	}

	if (new_size > buf->capacity - buf_canary_space()) {
		/* Only allow grow if this is the last buffer (ends at bump pointer) */
		size_t header_sz = buf_header_size();
		uint8_t *buf_end = (uint8_t *)buf + header_sz + buf->capacity;

		if (buf_end != buf->island->base + buf->island->used) {
			RAMCAST_UNLOCK();
			return -1;
		}
		if (RAMCAST_UNLIKELY(new_size > (size_t)-1 - buf_canary_space() - 31)) {
			RAMCAST_UNLOCK();
			return -1;
		}
		size_t new_capacity = RAMCAST_ALIGN_32(new_size + buf_canary_space());
		size_t diff = new_capacity - buf->capacity;

		if (buf->island->used > buf->island->high ||
		    diff > buf->island->high - buf->island->used) {
			RAMCAST_UNLOCK();
			return -1;
		}

		buf->island->used += diff;
		buf->capacity = new_capacity;
		buf->size = new_size;

		/* The trailing debug canary moved with capacity, and the leak
		 * tracker entry must report the new usable capacity. */
		ramcast_debug_canary_set(buf->data, buf->capacity);
		ramcast_debug_track_free(buf->data);
		ramcast_debug_track_alloc(buf->data,
			buf->capacity - buf_canary_space(), buf->tag,
			__FILE__, __LINE__);
	} else {
		buf->size = new_size;
	}

	RAMCAST_UNLOCK();
	return 0;
}

RAMCAST_ATTR_HOT void Mem_BufferDestroy(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf)))
		return;

	if (buf->type == RAMCAST_BUF_STATIC) {
		RAMCAST_LOCK();

		if (RAMCAST_UNLIKELY(!buf->island ||
		    buf->island->magic != RAMCAST_ISLAND_MAGIC ||
		    buf->island->locked)) {
			RAMCAST_UNLOCK();
			return;
		}

		ramcast_debug_canary_verify(buf->data, buf->capacity);

		/* Unlink from the island buffer list. */
		{
			ramcast_buffer_t *link = &buf->island->buffer_head;
			ramcast_buffer_t prev = NULL;
			while (*link && *link != buf) {
				prev = *link;
				link = &(*link)->next;
			}
			if (*link == buf) {
				*link = buf->next;
				if (buf->island->buffer_tail == buf)
					buf->island->buffer_tail = prev;
			}
		}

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

		buf->next = NULL;
		buf->magic = 0;

		RAMCAST_UNLOCK();
	} else {
		/* Unlink from the dynamic list first so dumps stop seeing it.
		 * Mem_Free handles fill/canary/tracking for the data block. */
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

		if (buf->data) {
			Mem_Free(buf->data);
			buf->data = NULL;
		}

		buf->magic = 0;

		/* Recycle the header (Internal Island is bump-only). */
		RAMCAST_LOCK();
		buf->next = dynamic_free_head;
		dynamic_free_head = buf;
		RAMCAST_UNLOCK();
	}
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferFirst(ramcast_island_t island)
{
	RAMCAST_LOCK();

	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !island->buffer_mode || !island->buffer_head)) {
		RAMCAST_UNLOCK();
		return NULL;
	}

	ramcast_buffer_t buf = island->buffer_head;
	RAMCAST_UNLOCK();
	return buf_valid(buf) ? buf : NULL;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferNext(ramcast_buffer_t buf)
{
	if (RAMCAST_UNLIKELY(!buf_valid(buf) ||
	    buf->type != RAMCAST_BUF_STATIC))
		return NULL;

	RAMCAST_LOCK();
	ramcast_buffer_t next = buf->next;
	RAMCAST_UNLOCK();
	return buf_valid(next) ? next : NULL;
}

RAMCAST_ATTR_HOT int Mem_BufferCount(ramcast_island_t island)
{
	int count = 0;
	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !island->buffer_mode || !island->buffer_head)) {
		RAMCAST_UNLOCK();
		return 0;
	}
	ramcast_buffer_t buf = island->buffer_head;
	while (buf && buf_valid(buf)) {
		count++;
		buf = buf->next;
	}
	RAMCAST_UNLOCK();
	return count;
}

RAMCAST_ATTR_HOT ramcast_buffer_t Mem_BufferFind(ramcast_island_t island,
	const char *name)
{
	if (RAMCAST_UNLIKELY(!name))
		return NULL;

	RAMCAST_LOCK();
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !island->buffer_mode || !island->buffer_head)) {
		RAMCAST_UNLOCK();
		return NULL;
	}
	ramcast_buffer_t buf = island->buffer_head;
	while (buf && buf_valid(buf)) {
		if (buf->name[0] && strncmp(buf->name, name,
			RAMCAST_BUFFER_NAME_LEN) == 0) {
			RAMCAST_UNLOCK();
			return buf;
		}
		buf = buf->next;
	}
	RAMCAST_UNLOCK();
	return NULL;
}

void Mem_IslandLock(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return;
	RAMCAST_LOCK();
	if (island->magic == RAMCAST_ISLAND_MAGIC)
		island->locked = 1;
	RAMCAST_UNLOCK();
}

void Mem_IslandUnlock(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC))
		return;
	RAMCAST_LOCK();
	if (island->magic == RAMCAST_ISLAND_MAGIC)
		island->locked = 0;
	RAMCAST_UNLOCK();
}

void Mem_DumpBuffers(ramcast_island_t island)
{
	if (RAMCAST_UNLIKELY(!island || island->magic != RAMCAST_ISLAND_MAGIC ||
	    !island->buffer_mode))
		return;

	RAMCAST_LOCK();
	if (island->magic != RAMCAST_ISLAND_MAGIC || !island->buffer_mode) {
		RAMCAST_UNLOCK();
		return;
	}
	ramcast_buffer_t buf = island->buffer_head;
	while (buf && buf_valid(buf)) {
		RAMCAST_LOG("  [BUF] '%-32s' tag=%d type=%s size=%s cap=%s\n",
			buf->name, buf->tag,
			buf->type == RAMCAST_BUF_STATIC ? "STATIC" : "DYNAMIC",
			mem_format_size(buf->size),
			mem_format_size(Mem_BufferCapacity(buf)));
		buf = buf->next;
	}
	RAMCAST_UNLOCK();
}

void Mem_DumpAllBuffers(void)
{
	if (!ramcast_pool) return;

	RAMCAST_LOCK();
	struct ramcast_island_s *isl = ramcast_island_head;
	while (isl) {
		if (isl->magic == RAMCAST_ISLAND_MAGIC && isl->buffer_mode) {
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
	RAMCAST_UNLOCK();
}
