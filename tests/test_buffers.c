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
	TEST("Locked island blocks Create/Destroy");

	ensure_heap();

	ramcast_island_t isl = Mem_CreateIsland("TestIsland",
		RAMCAST_MB(1), 100, RAMCAST_ISL_STATIC);
	CHECK(isl != NULL, "CreateIsland failed");

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "pre_lock", 64, 1);
	CHECK(buf != NULL, "Create before lock should work");

	Mem_IslandLock(isl);
	CHECK(isl->locked == 1, "Locked flag not set");

	ramcast_buffer_t blocked = Mem_BufferCreate(isl, "post_lock", 64, 1);
	CHECK(blocked == NULL, "Create should fail on locked island");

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
