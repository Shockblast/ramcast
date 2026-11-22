/* ramcast linker --wrap interceptors (optional companion object).
 *
 * Compiled into libramcast_wrap_*.a, NOT the base library, so embedders
 * opt in explicitly (keeps Valgrind/ASAN builds clean). Link with:
 *   -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc
 *   -Wl,--wrap=realloc -Wl,--wrap=memalign
 *
 * Routing mirrors the canonical embedder pattern:
 *   !Mem_IsReady() -> real allocator (pre-init, e.g. loader/startup)
 *   !Mem_Owns(ptr) -> real allocator (foreign pointer, never touch)
 *   island ptr     -> no-op on free (bump allocator has no per-block free)
 *   owned managed  -> Mem_* (validates magic/canary internally)
 * Owned pointers NEVER reach the real free: handing a ramcast address to
 * the system heap would corrupt it.
 */

#include <stdint.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include <ramcast/wrap.h>

/* Real-allocator symbols provided by --wrap. Declared at file scope. */
extern void *__real_malloc(size_t size);
extern void  __real_free(void *ptr);
extern void *__real_calloc(size_t nmemb, size_t size);
extern void *__real_realloc(void *ptr, size_t size);
extern void *__real_memalign(size_t alignment, size_t size);

static int g_wrap_tag = RC_TAG_NONE;
static Mem_WrapFallbackFn g_wrap_fallback;
static void *g_wrap_fallback_ctx;

void
Mem_WrapSetTag(int tag)
{
	g_wrap_tag = tag;
}

int
Mem_WrapGetTag(void)
{
	return g_wrap_tag;
}

void
Mem_WrapSetFallback(Mem_WrapFallbackFn fn, void *ctx)
{
	g_wrap_fallback = fn;
	g_wrap_fallback_ctx = ctx;
}

void
Mem_WrapClearFallback(void)
{
	g_wrap_fallback = 0;
	g_wrap_fallback_ctx = 0;
}

/* Consult the embedder fallback first; NULL declines to the normal path. */
static void *
wrap_fallback(size_t size, size_t align, int zero)
{
	if (g_wrap_fallback) {
		void *p = g_wrap_fallback(size, align, zero, g_wrap_fallback_ctx);

		if (p)
			return p;
	}
	return 0;
}

RAMCAST_ATTR_MALLOC void *
__wrap_malloc(size_t size)
{
	if (!Mem_IsReady())
		return __real_malloc(size);
	void *p = wrap_fallback(size, 1, 0);

	if (p)
		return p;
	return Mem_AllocTagged(size, g_wrap_tag);
}

void
__wrap_free(void *ptr)
{
	if (!ptr)
		return;
	if (!Mem_Owns(ptr)) {
		__real_free(ptr);
		return;
	}
	/* Island allocations use bump allocation: no per-block free. */
	if (Mem_IsIslandPtr(ptr))
		return;
	Mem_Free(ptr);
}

RAMCAST_ATTR_MALLOC void *
__wrap_calloc(size_t nmemb, size_t size)
{
	if (nmemb != 0 && size > (size_t)-1 / nmemb)
		return 0;
	if (!Mem_IsReady())
		return __real_calloc(nmemb, size);
	void *p = wrap_fallback(nmemb * size, 1, 1);

	if (p)
		return p;
	return Mem_CallocTagged(nmemb, size, g_wrap_tag);
}

RAMCAST_ATTR_MALLOC void *
__wrap_realloc(void *ptr, size_t size)
{
	if (!ptr) {
		if (!Mem_IsReady())
			return __real_malloc(size);
		void *p = wrap_fallback(size, 1, 0);

		if (p)
			return p;
		return Mem_AllocTagged(size, g_wrap_tag);
	}
	if (size == 0) {
		__wrap_free(ptr);
		return 0;
	}
	if (!Mem_Owns(ptr))
		return __real_realloc(ptr, size);
	/* Island pointers carry no per-block size: Mem_Realloc preserves the
	 * old pointer and returns NULL (clean OOM for the caller). */
	return Mem_Realloc(ptr, size);
}

RAMCAST_ATTR_MALLOC void *
__wrap_memalign(size_t alignment, size_t size)
{
	if (!Mem_IsReady())
		return __real_memalign(alignment, size);
	void *p = wrap_fallback(size, alignment ? alignment : 1, 0);

	if (p)
		return p;
	/* Managed-heap blocks are 32-byte aligned: satisfy any request up to
	 * 32 bytes in ramcast; larger alignments go to the real allocator
	 * (margin above the pool). Non-power-of-two alignments also fall
	 * through so the libc can return EINVAL as usual. */
	if (alignment != 0 && alignment <= 32 && (alignment & (alignment - 1)) == 0)
		return Mem_AllocTagged(size, g_wrap_tag);
	return __real_memalign(alignment, size);
}
