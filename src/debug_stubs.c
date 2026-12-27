#include <stddef.h>
#include <stdint.h>
#include <ramcast/ramcast.h>

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_log(int level, const char *file, int line,
                  const char *fmt, ...)
{
	(void)level; (void)file; (void)line; (void)fmt;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_panic(const char *file, int line, const char *msg)
{
	(void)file; (void)line; (void)msg;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_canary_set(void *user_data, size_t alloc_size)
{
	(void)user_data; (void)alloc_size;
}

RAMCAST_ATTR_COLD
int __attribute__((weak))
ramcast_debug_canary_verify(const void *user_data, size_t alloc_size)
{
	(void)user_data; (void)alloc_size;
	return 1;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_guard_set(uint32_t *addr, size_t count)
{
	(void)addr; (void)count;
}

RAMCAST_ATTR_COLD
int __attribute__((weak))
ramcast_debug_guard_verify(const uint32_t *addr, size_t count,
                           const char *island, const char *side)
{
	(void)addr; (void)count; (void)island; (void)side;
	return 1;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_track_alloc(void *ptr, size_t size, int tag,
                          const char *file, int line)
{
	(void)ptr; (void)size; (void)tag; (void)file; (void)line;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_track_free(void *ptr)
{
	(void)ptr;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_track_resize(void *ptr, size_t size)
{
	(void)ptr; (void)size;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_leak_dump(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_fill_init(void *ptr, size_t size)
{
	(void)ptr; (void)size;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_fill_dead(void *ptr, size_t size)
{
	(void)ptr; (void)size;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_lifecycle_init(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_lifecycle_shutdown(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_crash_dump(const char *trigger)
{
	(void)trigger;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
Mem_DebugSnapshot(const char *path)
{
	(void)path;
}
