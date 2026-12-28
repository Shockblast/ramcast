#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <ramcast/ramcast.h>

static int test_basic_alloc_free(void) {
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(8) });

	Mem_DebugCheck();

	void *p1 = Mem_Alloc(64);
	void *p2 = Mem_Alloc(128);
	void *p3 = Mem_Alloc(256);

	assert(p1 != NULL);
	assert(p2 != NULL);
	assert(p3 != NULL);

	RAMCAST_LOG("test_basic_alloc_free: p1=%p p2=%p p3=%p\n", p1, p2, p3);

	assert(((uintptr_t)p1 % 32) == 0);
	assert(((uintptr_t)p2 % 32) == 0);
	assert(((uintptr_t)p3 % 32) == 0);

	memset(p1, 0xAB, 64);
	memset(p2, 0xCD, 128);
	memset(p3, 0xEF, 256);

	Mem_DebugCheck();

	Mem_Free(p2);
	Mem_Free(p1);
	Mem_Free(p3);

	return 1;
}

static int test_canary_enabled(void) {
	assert(ramcast_dbg_flags & RAMCAST_DBG_CANARY);

	void *p = Mem_Alloc(64);
	assert(p != NULL);

	/* Write within bounds: should be safe */
	memset(p, 0x42, 64);

	/* Canary is at the tail (last 4 bytes after the aligned alloc).
	   With 32-byte alignment, a 64-byte alloc has 60 bytes usable if canary is active.
	   But since CANARY adds 4 bytes and then aligns to 32, the alloc_size is actually
	   (64+4) aligned to 32 = 96. The user gets 96-4=92 bytes. The canary is at offset 92. */
	Mem_DebugCheck();

	Mem_Free(p);
	return 1;
}

static int test_canary_overflow_detection(void) {
	/* Alloc 32: with the debug canary the block is 64 bytes and the
	   canary sits at offset Mem_BlockSize(p) (=60). Writing the full
	   64-byte block overwrites it; Mem_VerifyCanaries must report 1.
	   Then restore the canary so Mem_Free does not panic. */
	void *p = Mem_Alloc(32);
	assert(p != NULL);

	memset(p, 0xAA, 32);
	assert(Mem_VerifyCanaries("test_canary_ok") == 0);

	memset(p, 0xBB, 64); /* deliberate overflow into the canary */
	assert(Mem_VerifyCanaries("test_canary_dead") == 1);

	uint32_t canary = RAMCAST_CANARY_VALUE;
	memcpy((uint8_t *)p + Mem_BlockSize(p), &canary, sizeof(canary));
	assert(Mem_VerifyCanaries("test_canary_restored") == 0);

	Mem_Free(p);
	return 1;
}

/* Regression: writing the FULL declared size of a buffer (STATIC and
 * DYNAMIC) is legal use and must not trip the canary on destroy. The
 * canary belongs outside the user payload. */
static int test_buffer_canary_full_write(void) {
	ramcast_island_t isl = Mem_CreateIsland("CanaryBuf", 64 * 1024, 43, RAMCAST_ISL_STATIC);
	assert(isl != NULL);

	ramcast_buffer_t sbuf = Mem_BufferCreate(isl, "static100", 100, 1);
	assert(sbuf != NULL);
	memset(Mem_BufferData(sbuf), 0xAB, 100);
	Mem_BufferDestroy(sbuf); /* must not panic */

	ramcast_buffer_t dbuf = Mem_BufferCreateDynamic("dyn64", 64, 512, 7);
	assert(dbuf != NULL);
	memset(Mem_BufferData(dbuf), 0xCD, 64);
	Mem_BufferDestroy(dbuf); /* must not panic */
	return 1;
}

/* Regression: growing a STATIC buffer moves the trailing canary to the new
 * capacity. Destroying it must verify the relocated canary, not the old
 * payload bytes. */
static int test_buffer_static_resize_canary(void) {
	ramcast_island_t isl = Mem_CreateIsland("ResizeCanary", 64 * 1024, 45, RAMCAST_ISL_STATIC);
	assert(isl != NULL);

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "grow", 64, 11);
	assert(buf != NULL);
	assert(Mem_BufferResize(buf, 128) == 0);
	assert(Mem_BufferSize(buf) == 128);
	memset(Mem_BufferData(buf), 0x5A, 128);
	Mem_BufferDestroy(buf); /* must not panic */

	/* Capacity must exclude the canary tail: resizing to reported
	 * capacity and writing all of it must stay inside user payload. */
	ramcast_buffer_t cap = Mem_BufferCreate(isl, "cap", 100, 12);
	assert(cap != NULL);
	size_t usable = Mem_BufferCapacity(cap);
	assert(usable >= 100);
	assert(Mem_BufferResize(cap, usable) == 0);
	assert(Mem_BufferSize(cap) == usable);
	memset(Mem_BufferData(cap), 0x6B, usable);
	Mem_BufferDestroy(cap); /* must not panic */
	return 1;
}

/* STATIC buffer canaries must be covered by the global canary scan, not
 * only verified when the buffer is destroyed. */
static int test_static_buffer_canary_scan(void) {
	ramcast_island_t isl = Mem_CreateIsland("StaticCanary", 16 * 1024, 44, RAMCAST_ISL_STATIC);
	assert(isl != NULL);

	ramcast_buffer_t buf = Mem_BufferCreate(isl, "static_buf", 100, 1);
	assert(buf != NULL);

	uint8_t *data = Mem_BufferData(buf);
	size_t capacity = Mem_BufferCapacity(buf);
	assert(capacity >= 100);
	memset(data, 0x5A, capacity);
	assert(Mem_VerifyCanaries("static_canary_ok") == 0);

	uint32_t bad = 0;
	memcpy(data + capacity, &bad, sizeof(bad)); /* canary lives past usable capacity */
	assert(Mem_VerifyCanaries("static_canary_dead") == 1);

	uint32_t canary = RAMCAST_CANARY_VALUE;
	memcpy(data + capacity, &canary, sizeof(canary));
	assert(Mem_VerifyCanaries("static_canary_restored") == 0);

	Mem_BufferDestroy(buf);
	return 1;
}

static int test_realloc_in_place_debug(void) {
	void *a = Mem_Alloc(64);
	assert(a != NULL);
	void *b = Mem_Alloc(64);
	assert(b != NULL);
	Mem_Free(b);

	void *a2 = Mem_Realloc(a, 256);
	assert(a2 == a);
	assert(Mem_BlockSize(a2) >= 256);
	memset(a2, 0x5A, 256);
	assert(Mem_VerifyCanaries("realloc_grow") == 0);

	void *s = Mem_Realloc(a2, 32);
	assert(s == a2);
	assert(Mem_BlockSize(s) >= 32);
	memset(s, 0xA5, 32);
	assert(Mem_VerifyCanaries("realloc_shrink") == 0);
	Mem_Free(s);
	return 1;
}

static int test_double_free_safe(void) {
	void *p = Mem_Alloc(64);
	assert(p != NULL);
	Mem_Free(p);
	Mem_Free(p); /* must be rejected as already free, not panic */
	return 1;
}

static int test_erase_tag_debug_zero(void) {
	const int tag = RC_TAG_USER_BASE + 77;
	uint8_t *p = (uint8_t *)Mem_AllocTagged(256, tag);
	assert(p != NULL);
	memset(p, 0xAB, 256);
	Mem_EraseTag(tag);
	volatile uint8_t *vp = p;
	for (int i = 0; i < 32; i++)
		assert(vp[i] == 0);
	return 1;
}

static char leak_capture[16384];
static size_t leak_capture_len = 0;
static void capture_log_cb(int level, const char *msg) {
	(void)level;
	if (!msg) return;
	size_t n = strlen(msg);
	if (leak_capture_len + n >= sizeof(leak_capture)) return;
	memcpy(leak_capture + leak_capture_len, msg, n);
	leak_capture_len += n;
	leak_capture[leak_capture_len] = '\0';
}

/* The leak report must actually detect a deliberate leak and go
 * quiet after the block is freed (requires a working tracker). */
static int test_leak_report_detects(void) {
	Mem_SetDebugCallback(capture_log_cb);

	void *leak = Mem_Alloc(64);
	assert(leak != NULL);

	leak_capture_len = 0; leak_capture[0] = '\0';
	Mem_DebugLeakReport();
	assert(strstr(leak_capture, "LEAK") != NULL);
	assert(strstr(leak_capture, ".c:") != NULL); /* source location present */

	Mem_Free(leak);
	leak_capture_len = 0; leak_capture[0] = '\0';
	Mem_DebugLeakReport();
	assert(strstr(leak_capture, "LEAK #") == NULL);

	Mem_SetDebugCallback(NULL);
	return 1;
}

static int count_substr(const char *hay, const char *needle) {
	int count = 0;
	const char *p = hay;
	while ((p = strstr(p, needle)) != NULL) {
		count++;
		p += strlen(needle);
	}
	return count;
}

/* DYNAMIC data must be tracked exactly once across resize/free. */
static int test_dynamic_tracker_single(void) {
	Mem_SetDebugCallback(capture_log_cb);

	ramcast_buffer_t b = Mem_BufferCreateDynamic("dyn_track", 64, 512, 7);
	assert(b != NULL);
	assert(Mem_BufferResize(b, 512) == 0);

	leak_capture_len = 0; leak_capture[0] = '\0';
	Mem_DebugLeakReport();
	assert(count_substr(leak_capture, "LEAK #") == 1);

	Mem_BufferDestroy(b);
	leak_capture_len = 0; leak_capture[0] = '\0';
	Mem_DebugLeakReport();
	assert(count_substr(leak_capture, "LEAK #") == 0);

	Mem_SetDebugCallback(NULL);
	return 1;
}

static int test_guard_verification(void) {
	ramcast_island_t isl = Mem_CreateIsland("GuardedZone", 64 * 1024, 42, RAMCAST_ISL_STATIC);
	assert(isl != NULL);

	void *a1 = Mem_IslandAlloc(isl, 1024);
	assert(a1 != NULL);

	memset(a1, 0x77, 1024);

	int ok = Mem_CheckGuards(isl);
	assert(ok == 1);

	Mem_DebugCheck();

	Mem_ClearIsland(isl);

	/* Check leak detection output */
	Mem_DebugLeakReport();

	return 1;
}

static int test_log_levels(void) {
	RAMCAST_LOG("logging at default level\n");

	Mem_SetDebugLevel(RC_DBG_ERROR);
	RAMCAST_LOG("this should NOT print (level WARN > ERROR)\n");

	Mem_SetDebugLevel(RC_DBG_TRACE);
	RAMCAST_LOG("this SHOULD print (level TRACE >= TRACE)\n");

	Mem_SetDebugLevel(RC_DBG_WARN);

	return 1;
}

static int test_fill_patterns(void) {
	void *p = Mem_Alloc(64);
	assert(p != NULL);

	/* Fresh allocations are stamped 0xCD. */
	uint32_t v;
	memcpy(&v, p, sizeof(v));
	assert(v == 0xCDCDCDCDu);

	memset(p, 0x99, 64);
	Mem_Free(p);

	/* Reading freed memory here is deliberate: verify the 0xFA
	   poison the debug companion stamps on free. */
	memcpy(&v, p, sizeof(v));
	assert(v == 0xFAFAFAFAu);

	/* Allocate the same size again - might get the same block back */
	void *p2 = Mem_Alloc(64);
	assert(p2 != NULL);
	Mem_Free(p2);

	return 1;
}

static int test_stats_with_debug(void) {
	MemStats st;
	Mem_GetStats(&st);

	RAMCAST_LOG("Stats: total=%zu used=%zu free=%zu managed_used=%zu managed_free=%zu frag=%d\n",
	            st.total_ram, st.total_used, st.total_free,
	            st.managed_used, st.managed_free, st.fragmentation_score);

	assert(st.total_ram > 0);
	assert(st.managed_used <= st.total_ram);
	assert(st.total_used <= st.total_ram);

	Mem_DebugCheck();

	return 1;
}

static int test_crash_dump(void) {
	/* Should not crash, just print crash dump */
	Mem_DebugCrashDump();

	return 1;
}

static int test_leak_report_clean(void) {
	void *p1 = Mem_Alloc(64);
	void *p2 = Mem_Alloc(128);
	void *p3 = Mem_Alloc(256);

	assert(p1 && p2 && p3);

	Mem_Free(p1);
	Mem_Free(p2);
	Mem_Free(p3);

	Mem_DebugLeakReport();

	return 1;
}

int main(void) {
	RAMCAST_LOG("=== Debug Library Test Suite ===\n");

	RAMCAST_LOG("1. test_basic_alloc_free...\n");
	assert(test_basic_alloc_free());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("2. test_canary_enabled...\n");
	assert(test_canary_enabled());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("3. test_canary_overflow_detection...\n");
	assert(test_canary_overflow_detection());
	RAMCAST_LOG("   PASSED\n");
	assert(test_buffer_canary_full_write());
	RAMCAST_LOG("   PASSED\n");
	assert(test_buffer_static_resize_canary());
	RAMCAST_LOG("   PASSED\n");
	assert(test_static_buffer_canary_scan());
	RAMCAST_LOG("   PASSED\n");
	assert(test_realloc_in_place_debug());
	RAMCAST_LOG("   PASSED\n");
	assert(test_double_free_safe());
	RAMCAST_LOG("   PASSED\n");
	assert(test_erase_tag_debug_zero());
	RAMCAST_LOG("   PASSED\n");
	assert(test_leak_report_detects());
	assert(test_dynamic_tracker_single());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("4. test_guard_verification...\n");
	assert(test_guard_verification());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("5. test_log_levels...\n");
	assert(test_log_levels());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("6. test_fill_patterns...\n");
	assert(test_fill_patterns());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("7. test_stats_with_debug...\n");
	assert(test_stats_with_debug());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("8. test_crash_dump...\n");
	assert(test_crash_dump());
	RAMCAST_LOG("   PASSED\n");

	RAMCAST_LOG("9. test_leak_report_clean...\n");
	assert(test_leak_report_clean());
	RAMCAST_LOG("   PASSED\n");

	Mem_DebugLeakReport();

	RAMCAST_LOG("\n=== ALL DEBUG TESTS PASSED ===\n");

#ifdef PLATFORM_LINUX
	return 0;
#else
	while(1);
#endif
}
