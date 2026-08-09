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

RAMCAST_ATTR_COLD
int __attribute__((weak))
Mem_DebugServerStartUnix(const char *socket_path)
{
	(void)socket_path;
	return -1;
}

RAMCAST_ATTR_COLD
int __attribute__((weak))
Mem_DebugServerStartTcp(uint16_t port)
{
	(void)port;
	return -1;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
Mem_DebugServerStop(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
Mem_DebugServerPoll(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_ipc_notify(unsigned int category)
{
	(void)category;
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_ipc_init(void)
{
}

RAMCAST_ATTR_COLD
void __attribute__((weak))
ramcast_debug_ipc_event(unsigned int category, uint64_t ptr,
                        size_t size, int tag, const char *file, int line)
{
	(void)category; (void)ptr; (void)size; (void)tag; (void)file; (void)line;
}
