/* ramcast wrap-interceptor test (PC-only, linked with --wrap).
 *
 * Build: gcc ... tests/test_wrap.c -lramcast_wrap_pc -lramcast_pc \
 *          -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc \
 *          -Wl,--wrap=realloc -Wl,--wrap=memalign
 * Directly exercises __wrap_* plus the Mem_Wrap* configuration API.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include <ramcast/wrap.h>

extern void *__real_malloc(size_t size);
extern void __real_free(void *ptr);
extern void *__wrap_malloc(size_t size);
extern void __wrap_free(void *ptr);
extern void *__wrap_calloc(size_t nmemb, size_t size);
extern void *__wrap_realloc(void *ptr, size_t size);
extern void *__wrap_memalign(size_t alignment, size_t size);

static int fb_calls;
static int fb_last_zero;
static void *
test_fallback(size_t size, size_t align, int zero, void *ctx)
{
	(void)ctx;
	fb_calls++;
	fb_last_zero = zero;
	if (size >= 1024) {
		void *p = __real_malloc(size);

		(void)align;
		if (p && zero)
			memset(p, 0, size);
		return p;
	}
	return 0;
}

int
main(void)
{
	/* Pre-init: wrappers fall through to the real allocator. */
	assert(Mem_IsReady() == 0);
	void *early = __wrap_malloc(64);

	assert(early != 0);
	assert(Mem_Owns(early) == 0);
	__wrap_free(early);
	__wrap_free(0);

	Mem_Init(&(MemConfig){ .pool_size = RAMCAST_MB(8), .heap_size = RAMCAST_MB(1) });
	assert(Mem_IsReady() == 1);

	Mem_WrapSetTag(RC_TAG_NONE);
	assert(Mem_WrapGetTag() == RC_TAG_NONE);

	/* malloc/free round-trip through the managed heap. */
	void *p = __wrap_malloc(64);

	assert(p != 0);
	assert(Mem_Owns(p) == 1);
	assert(Mem_IsManaged(p) == 1);
	memset(p, 0xAB, 64);
	__wrap_free(p);

	/* Foreign pointers always go back to the real allocator. */
	void *foreign = __real_malloc(32);

	assert(foreign != 0);
	assert(Mem_Owns(foreign) == 0);
	__wrap_free(foreign);

	/* calloc: overflow guard + zeroing. */
	assert(__wrap_calloc((size_t)-1, 2) == 0);
	assert(__wrap_calloc(2, (size_t)-1) == 0);
	unsigned char *c = __wrap_calloc(16, 4);

	assert(c != 0);
	assert(Mem_Owns(c) == 1);
	for (int i = 0; i < 64; i++)
		assert(c[i] == 0);
	__wrap_free(c);

	/* realloc: NULL behaves like malloc, growth preserves content. */
	void *r = __wrap_realloc(0, 32);

	assert(r != 0 && Mem_Owns(r) == 1);
	memset(r, 0x5A, 32);
	void *r2 = __wrap_realloc(r, 128);

	assert(r2 != 0 && Mem_Owns(r2) == 1);
	assert(((unsigned char *)r2)[0] == 0x5A);
	assert(__wrap_realloc(r2, 0) == 0);

	/* Island pointers: free is a safe no-op, realloc preserves + NULL. */
	ramcast_island_t isl = Mem_CreateIsland("wrap_test", 4096, 4242, RAMCAST_ISL_STATIC);

	assert(isl != 0);
	void *ip = Mem_IslandAlloc(isl, 64);

	assert(ip != 0);
	assert(Mem_Owns(ip) == 1);
	assert(Mem_IsIslandPtr(ip) == 1);
	__wrap_free(ip); /* must not crash or corrupt */
	assert(__wrap_realloc(ip, 128) == 0);
	Mem_DestroyIsland(isl);

	/* memalign: <=32 via ramcast, larger via the real allocator. */
	void *a32 = __wrap_memalign(32, 64);

	assert(a32 != 0);
	assert(Mem_Owns(a32) == 1);
	assert(((uintptr_t)a32 & 31) == 0);
	__wrap_free(a32);
	void *a64 = __wrap_memalign(64, 64);

	assert(a64 != 0);
	assert(Mem_Owns(a64) == 0);
	assert(((uintptr_t)a64 & 63) == 0);
	__wrap_free(a64);

	/* Fallback hook: diverted before ramcast, zero flag honored. */
	Mem_WrapSetFallback(test_fallback, 0);
	fb_calls = 0;
	void *small = __wrap_malloc(64);

	assert(small != 0 && Mem_Owns(small) == 1 && fb_calls == 1);
	__wrap_free(small);
	void *big = __wrap_malloc(2048);

	assert(big != 0 && Mem_Owns(big) == 0 && fb_last_zero == 0);
	__wrap_free(big);
	fb_calls = 0;
	void *bigz = __wrap_calloc(2048, 1);

	assert(bigz != 0 && Mem_Owns(bigz) == 0 && fb_last_zero == 1);
	assert(((unsigned char *)bigz)[0] == 0 && ((unsigned char *)bigz)[2047] == 0);
	__wrap_free(bigz);
	Mem_WrapClearFallback();
	void *plain = __wrap_malloc(2048);

	assert(plain != 0 && Mem_Owns(plain) == 1);
	__wrap_free(plain);

	printf("PASS test_wrap\n");
	return 0;
}
