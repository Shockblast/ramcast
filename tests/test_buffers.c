#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "dreamcast/screen.h"
#define printf tprintf
#endif

static int tests_run = 0;
static int tests_passed = 0;
static int heap_initialized = 0;

static void ensure_heap(void)
{
	if (!heap_initialized) {
		Mem_Init(&(MemConfig){.pool_size = RAMCAST_MB(32),
		                       .heap_size = RAMCAST_MB(4)});
		heap_initialized = 1;
	}
}

#define TEST(name) do { \
	tests_run++; \
	printf("  TEST %s ... ", name); \
} while(0)

#define PASS() do { \
	printf("PASS\n"); \
	tests_passed++; \
} while(0)

#define FAIL(msg) do { \
	printf("FAIL: %s\n", msg); \
} while(0)

#define CHECK(cond, msg) do { \
	if (!(cond)) { FAIL(msg); return; } \
} while(0)

static void test_create_and_accessors(void)
{
	TEST("Create + accessors");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "textures",
		RAMCAST_KB(256), 1001);
	CHECK(buf != NULL, "BufferCreate returned NULL");
	CHECK(buf->magic == RAMCAST_BUFFER_MAGIC, "Bad magic");

	void *data = Mem_BufferData(buf);
	CHECK(data != NULL, "BufferData null");
	CHECK(((uintptr_t)data & 31) == 0, "Data not 32B aligned");

	CHECK(strcmp(Mem_BufferName(buf), "textures") == 0, "Bad name");
	CHECK(Mem_BufferSize(buf) == RAMCAST_KB(256), "Bad size");
	CHECK(Mem_BufferCapacity(buf) >= RAMCAST_KB(256), "Capacity < size");
	CHECK(Mem_BufferTag(buf) == 1001, "Bad tag");
	CHECK(Mem_BufferType(buf) == RAMCAST_BUF_STATIC, "Bad type");
	CHECK(Mem_BufferIsland(buf) == isl, "Bad island");

	PASS();
}

static void test_load_and_zero(void)
{
	TEST("Load + Zero");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "data",
		RAMCAST_KB(64), 0);
	CHECK(buf != NULL, "BufferCreate failed");

	uint8_t src[64];
	memset(src, 0xAB, sizeof(src));
	Mem_BufferLoad(buf, src, sizeof(src));

	uint8_t *d = (uint8_t *)Mem_BufferData(buf);
	for (int i = 0; i < (int)sizeof(src); i++)
		CHECK(d[i] == 0xAB, "Load data mismatch");

	Mem_BufferZero(buf);
	for (int i = 0; i < (int)sizeof(src); i++)
		CHECK(d[i] == 0x00, "Zero failed");

	Mem_BufferFill(buf, 0xCD);
	for (int i = 0; i < (int)sizeof(src); i++)
		CHECK(d[i] == 0xCD, "Fill failed");

	PASS();
}

static void test_find_and_walk(void)
{
	TEST("Find + Walk");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "buf_a", 64, 1);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "buf_b", 64, 2);
	ramcast_buffer_t c = Mem_BufferCreate(isl, "buf_c", 64, 3);
	CHECK(a && b && c, "Create failed");

	ramcast_buffer_t found = Mem_BufferFind(isl, "buf_b");
	CHECK(found == b, "Find returned wrong buf");
	CHECK(Mem_BufferFind(isl, "nonexistent") == NULL, "Find should be NULL");

	CHECK(Mem_BufferCount(isl) == 3, "Bad count");

	ramcast_buffer_t cur = Mem_BufferFirst(isl);
	CHECK(cur == a, "First should be a");
	cur = Mem_BufferNext(cur);
	CHECK(cur == b, "Next should be b");
	cur = Mem_BufferNext(cur);
	CHECK(cur == c, "Next should be c");
	cur = Mem_BufferNext(cur);
	CHECK(cur == NULL, "Next should be NULL");

	PASS();
}

static void test_destroy_and_pop_last(void)
{
	TEST("Destroy + pop-last");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "a", 128, 1);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "b", 128, 2);
	CHECK(a && b, "Create failed");

	size_t used_before = isl->used;

	Mem_BufferDestroy(b);
	CHECK(b->magic == 0, "Magic not cleared");
	CHECK(isl->used < used_before, "pop-last failed: used didn't decrease");
	CHECK(isl->buffer_mode == 1, "buffer_mode should still be 1 (a still exists)");

	Mem_BufferDestroy(a);
	CHECK(a->magic == 0, "Magic not cleared");
	CHECK(isl->used == 0, "After destroying all, used should be 0");
	CHECK(isl->buffer_mode == 0, "buffer_mode should be 0 after all destroyed");

	PASS();
}

static void test_destroy_middle_no_pop(void)
{
	TEST("Destroy middle = no pop");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "a", 128, 1);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "b", 128, 2);
	ramcast_buffer_t c = Mem_BufferCreate(isl, "c", 128, 3);
	CHECK(a && b && c, "Create failed");

	size_t used_before = isl->used;

	Mem_BufferDestroy(b);
	CHECK(b->magic == 0, "Magic not cleared");
	CHECK(isl->used == used_before, "Used should NOT decrease (middle buffer)");

	a = Mem_BufferFirst(isl);
	CHECK(a != NULL, "a should still be first");
	CHECK(a->magic == RAMCAST_BUFFER_MAGIC, "a should be valid");

	PASS();
}

static void test_resize_static_last(void)
{
	TEST("Resize static (last buffer)");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "growable", 64, 1);
	CHECK(buf != NULL, "Create failed");
	CHECK(buf->size == 64, "Bad initial size");

	int rc = Mem_BufferResize(buf, 256);
	CHECK(rc == 0, "Resize failed");
	CHECK(buf->size == 256, "Size not updated");

	PASS();
}

static void test_resize_static_middle(void)
{
	TEST("Resize static (middle) fails");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "a", 64, 1);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "b", 64, 2);
	CHECK(a && b, "Create failed");

	int rc = Mem_BufferResize(a, 128);
	CHECK(rc == -1, "Resize should fail for middle buffer");

	PASS();
}

static void test_clear_invalidates_epoch(void)
{
	TEST("Clear invalidates buffers via epoch");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "temp", 64, 1);
	CHECK(buf != NULL, "Create failed");
	CHECK(buf->epoch == 1, "Bad initial epoch");

	Mem_ClearIsland(isl);
	CHECK(isl->epoch == 2, "Epoch should increment");

	ramcast_buffer_t f = Mem_BufferFirst(isl);
	CHECK(f == NULL, "First should return NULL after clear");

	PASS();
}

static void test_locked_island(void)
{
	TEST("Locked island freezes mutations");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");
	ramcast_island_t other = Mem_CreateIsland("OtherIsland",
		RAMCAST_KB(64), 101, RAMCAST_ISL_STATIC);
	CHECK(other != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "pre_lock", 64, 1);
	CHECK(buf != NULL, "Create before lock should work");
	size_t used_before = isl->used;

	Mem_IslandLock(isl);
	CHECK(isl->locked == 1, "Locked flag not set");

	ramcast_buffer_t blocked = Mem_BufferCreate(isl, "post_lock", 64, 1);
	CHECK(blocked == NULL, "Create should fail on locked island");
	CHECK(Mem_IslandAlloc(isl, 64) == NULL,
		"IslandAlloc should fail on locked island");
	CHECK(Mem_IslandAllocHigh(isl, 64) == NULL,
		"IslandAllocHigh should fail on locked island");
	CHECK(Mem_IslandRelease(isl, 0) == -1,
		"IslandRelease should fail on locked island");
	CHECK(Mem_IslandHighRelease(isl, isl->size) == -1,
		"IslandHighRelease should fail on locked island");
	CHECK(Mem_BufferResize(buf, 32) == -1,
		"Resize should fail on locked island");
	Mem_SetFallback(isl, other);
	CHECK(isl->fallback == NULL,
		"SetFallback should be ignored on locked island");

	Mem_ClearIsland(isl);
	CHECK(isl->used == used_before,
		"ClearIsland must be a no-op on locked island");
	Mem_EraseIsland(isl);
	CHECK(Mem_BufferData(buf) != NULL,
		"EraseIsland must not invalidate buffers on locked island");
	Mem_DestroyIsland(isl);
	CHECK(isl->magic == RAMCAST_ISLAND_MAGIC,
		"DestroyIsland must refuse locked island");

	Mem_IslandUnlock(isl);
	CHECK(isl->locked == 0, "Unlock didn't clear flag");

	ramcast_buffer_t ok = Mem_BufferCreate(isl, "post_unlock", 64, 1);
	CHECK(ok != NULL, "Create should work after unlock");

	PASS();
}

static void test_dynamic_create_destroy(void)
{
	TEST("DYNAMIC create + destroy");

	Mem_Init(&(MemConfig){.pool_size = RAMCAST_MB(32),
	                       .heap_size = RAMCAST_MB(4)});

	ramcast_buffer_t buf = Mem_BufferCreateDynamic("dynamic_buf",
		RAMCAST_KB(16), RAMCAST_KB(64), 200);
	CHECK(buf != NULL, "CreateDynamic failed (heap not init?)");
	CHECK(buf->magic == RAMCAST_BUFFER_MAGIC, "Bad magic");
	CHECK(buf->type == RAMCAST_BUF_DYNAMIC, "Bad type");
	CHECK(buf->island == NULL, "DYNAMIC should have no island");
	CHECK(buf->size == RAMCAST_KB(16), "Bad size");
	CHECK(buf->tag == 200, "Bad tag");
	CHECK(strcmp(Mem_BufferName(buf), "dynamic_buf") == 0, "Bad name");

	void *data = Mem_BufferData(buf);
	CHECK(data != NULL, "Data null");

	Mem_BufferDestroy(buf);
	PASS();
}

static void test_dynamic_resize(void)
{
	TEST("DYNAMIC resize + max_size");

	Mem_Init(&(MemConfig){.pool_size = RAMCAST_MB(32),
	                       .heap_size = RAMCAST_MB(4)});

	ramcast_buffer_t buf = Mem_BufferCreateDynamic("resizable",
		64, 512, 10);
	CHECK(buf != NULL, "CreateDynamic failed");

	int rc = Mem_BufferResize(buf, 256);
	CHECK(rc == 0, "Resize failed");
	CHECK(buf->size == 256, "Size not updated");

	rc = Mem_BufferResize(buf, 700);
	CHECK(rc == -1, "Resize should fail beyond max_size");

	rc = Mem_BufferResize(buf, 0);
	CHECK(rc == -1, "Resize to 0 should fail");

	rc = Mem_BufferResize(buf, 32);
	CHECK(rc == 0, "Shrink failed");
	CHECK(buf->size == 32, "Shrink size not updated");

	Mem_BufferDestroy(buf);
	PASS();
}

static void test_tags_preserved(void)
{
	TEST("Tags preserved");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), RC_TAG_ENTITIES, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "models", 64, 2001);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "sounds", 64, 2002);
	CHECK(a && b, "Create failed");

	CHECK(Mem_BufferTag(a) == 2001, "Tag a wrong");
	CHECK(Mem_BufferTag(b) == 2002, "Tag b wrong");

	PASS();
}

/* Regression: after ClearIsland the stale handle must be fully invalidated
 * through the public accessors, not just through First/Next enumeration.
 * Once the bump slot is reused, the raw-pointer handles alias inherently. */
static void test_epoch_stale_handle(void)
{
	TEST("Epoch invalidates stale handle accessors");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("EpochIsl",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "temp", 4096, 1);
	CHECK(buf != NULL, "Create failed");

	Mem_ClearIsland(isl);
	CHECK(Mem_BufferData(buf) == NULL, "Stale handle still returns data");
	CHECK(Mem_BufferName(buf) == NULL, "Stale handle still returns name");
	CHECK(Mem_BufferSize(buf) == 0, "Stale handle still returns size");

	ramcast_buffer_t b2 = Mem_BufferCreate(isl, "new", 4096, 2);
	CHECK(b2 != NULL, "Recreate failed");
	/* Handles are raw pointers into bump memory: once the slot is
	 * reused the old handle and the new buffer are literally the
	 * same address and cannot be distinguished. The contract is
	 * that handles must not be touched after Clear at all; the
	 * epoch check above covers the window before reuse. */
	CHECK(b2 == buf, "Expected bump slot reuse for this regression");
	CHECK(strcmp(Mem_BufferName(b2), "new") == 0, "New buffer broken");

	PASS();
}

/* Regression: destroying the FIRST buffer must not break enumeration of
 * the remaining ones. */
static void test_destroy_first_enumeration(void)
{
	TEST("Destroy first buffer keeps enumeration");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("DFirstIsl",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t a = Mem_BufferCreate(isl, "a", 128, 1);
	ramcast_buffer_t b = Mem_BufferCreate(isl, "b", 128, 2);
	ramcast_buffer_t c = Mem_BufferCreate(isl, "c", 128, 3);
	CHECK(a && b && c, "Create failed");

	Mem_BufferDestroy(a);
	CHECK(Mem_BufferFirst(isl) == b, "First should be b after destroying a");
	CHECK(Mem_BufferNext(b) == c, "Next(b) should be c");
	CHECK(Mem_BufferNext(c) == NULL, "Next(c) should be NULL");
	CHECK(Mem_BufferCount(isl) == 2, "Count should be 2");
	CHECK(Mem_BufferFind(isl, "c") == c, "Find(c) failed");

	PASS();
}

/* Regression: plain island bump allocations before the first buffer must
 * not break buffer enumeration. */
static void test_mix_island_alloc(void)
{
	TEST("IslandAlloc before BufferCreate");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("MixIsl",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	void *raw = Mem_IslandAlloc(isl, 64);
	CHECK(raw != NULL, "IslandAlloc failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "buf", 128, 1);
	CHECK(buf != NULL, "BufferCreate failed");
	CHECK(Mem_BufferFirst(isl) == buf, "First should find the buffer");
	CHECK(Mem_BufferCount(isl) == 1, "Count should be 1");
	CHECK(Mem_BufferFind(isl, "buf") == buf, "Find failed");

	PASS();
}

/* Regression: creating/destroying dynamic buffers must recycle the
 * Internal Island header instead of leaking it. */
static void test_dynamic_recycle_loop(void)
{
	TEST("Dynamic create/destroy recycles header");

	ensure_heap();

	for (int i = 0; i < 600; i++) {
		ramcast_buffer_t buf = Mem_BufferCreateDynamic("loop", 32, 64, 1);
		CHECK(buf != NULL, "CreateDynamic exhausted Internal Island");
		Mem_BufferDestroy(buf);
	}

	PASS();
}

/* Regression: DYNAMIC data must stay on the managed heap even when its
 * tag is also used by an island. */
static void test_dynamic_island_tag(void)
{
	TEST("DYNAMIC buffer ignores island tag routing");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("DynTagIsl",
		RAMCAST_KB(64), 77, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreateDynamic("dyn_tag", 128, 1024, 77);
	CHECK(buf != NULL, "CreateDynamic failed");
	CHECK(buf->data != NULL, "Data null");
	CHECK(Mem_IsManaged(buf->data), "Data must be on managed heap");
	CHECK(isl->used == 0, "Island must not receive DYNAMIC data");

	CHECK(Mem_BufferResize(buf, 512) == 0, "Resize failed");
	memset(Mem_BufferData(buf), 0x33, 512);
	CHECK(((uint8_t *)Mem_BufferData(buf))[511] == 0x33, "Data mismatch");

	Mem_BufferDestroy(buf);
	CHECK(isl->used == 0, "Island used changed after destroy");
	CHECK(Mem_BufferCount(isl) == 0, "Island should have no buffers");

	PASS();
}

/* Region handles must fail safely after destroy. */
static void test_region_stale_handle(void)
{
	TEST("Region stale handle checks");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("RegStaleIsl",
		RAMCAST_KB(64), 102, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_region_t r = Mem_RegionCreate(isl, "stale", isl->base, 1024, 1);
	CHECK(r != NULL, "RegionCreate failed");
	CHECK(Mem_RegionSize(r) == 1024, "RegionSize failed");
	CHECK(strcmp(Mem_RegionName(r), "stale") == 0, "RegionName failed");
	Mem_RegionDestroy(r);
	CHECK(Mem_RegionUsed(r) == 0, "Destroyed region Used should be 0");
	CHECK(Mem_RegionSize(r) == 0, "Destroyed region Size should be 0");
	CHECK(Mem_RegionName(r) == NULL, "Destroyed region Name should be NULL");
	CHECK(Mem_RegionNext(r) == NULL, "Next on destroyed region should be NULL");

	PASS();
}

/* Regression: region nodes recycle, and Next filters by island like
 * First does. */
static void test_region_recycle_and_next(void)
{
	TEST("Region recycle + Next island filter");

	ensure_heap();

	ramcast_island_t isl1 = Mem_CreateIsland("RegIsl1",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	ramcast_island_t isl2 = Mem_CreateIsland("RegIsl2",
		RAMCAST_MB(1), 101, RAMCAST_ISL_STATIC);
	CHECK(isl1 && isl2, "CreateIsland failed");

	ramcast_region_t r1 = Mem_RegionCreate(isl1, "r1", isl1->base, 4096, 1);
	ramcast_region_t r2 = Mem_RegionCreate(isl2, "r2", isl2->base, 4096, 2);
	ramcast_region_t r3 = Mem_RegionCreate(isl1, "r3", isl1->base + 8192, 4096, 3);
	CHECK(r1 && r2 && r3, "RegionCreate failed");
	CHECK(Mem_RegionFirst(isl1) == r3, "First(isl1) should be newest r3");
	CHECK(Mem_RegionNext(r3) == r1, "Next(r3) should skip isl2 and reach r1");
	CHECK(Mem_RegionNext(r1) == NULL, "Next(r1) should be NULL within isl1");
	CHECK(Mem_RegionFirst(isl2) == r2, "First(isl2) should be r2");

	for (int i = 0; i < 400; i++) {
		ramcast_region_t r = Mem_RegionCreate(isl1, "loop", isl1->base, 64, 1);
		CHECK(r != NULL, "RegionCreate exhausted Internal Island");
		Mem_RegionDestroy(r);
	}

	PASS();
}

int main(void)
{
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("\n===== RAMCAST BUFFER TESTS =====\n\n");

	test_create_and_accessors();
	test_load_and_zero();
	test_find_and_walk();
	test_destroy_and_pop_last();
	test_destroy_middle_no_pop();
	test_resize_static_last();
	test_resize_static_middle();
	test_clear_invalidates_epoch();
	test_locked_island();
	test_dynamic_create_destroy();
	test_dynamic_resize();
	test_tags_preserved();
	test_epoch_stale_handle();
	test_destroy_first_enumeration();
	test_mix_island_alloc();
	test_dynamic_recycle_loop();
	test_dynamic_island_tag();
	test_region_stale_handle();
	test_region_recycle_and_next();

	printf("\n===== RESULTS: %d/%d passed =====\n", tests_passed, tests_run);

	if (tests_passed == tests_run) {
		printf("ALL BUFFER TESTS PASSED!\n");
#ifdef PLATFORM_LINUX
		return 0;
#elif defined(PLATFORM_DREAMCAST)
		screen_verdict(1, "test_buffers");
		screen_halt();
		return 0;
#else
		while (1);
#endif
	} else {
		printf("SOME TESTS FAILED!\n");
#ifdef PLATFORM_DREAMCAST
		screen_verdict(0, "test_buffers");
		screen_halt();
#endif
		return 1;
	}
}
