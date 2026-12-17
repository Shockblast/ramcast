#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <ramcast/ramcast.h>

/*
 * Regression test for the missing MANAGED_UNLOCK() on the successful
 * allocation path of Mem_AllocTaggedInternal() (fixed in 554b40c).
 *
 * On Linux the allocator lock is a recursive mutex: a single-threaded test
 * keeps working even when the lock is leaked, because the same thread owns
 * the mutex and can re-enter it. With two threads, the thread that first
 * allocates leaks the mutex on the buggy library and the other thread blocks
 * forever in Mem_Alloc/Mem_AllocTagged. The harness timeout (or alarm below)
 * turns that deadlock into a failed test; the fixed library joins cleanly.
 *
 * On Dreamcast the equivalent failure leaves IRQs masked and breaks other
 * threads (e.g. the KOS music I/O thread); this test is PC-only because it
 * uses pthreads.
 */

#define THREAD_ITERATIONS 2000

static volatile int start_flag;
static volatile int ready_count;

typedef struct
{
	int id;
	int failed;
} worker_arg;

static void *
alloc_worker(void *arg)
{
	worker_arg *w = (worker_arg *)arg;
	int i;

	__atomic_add_fetch(&ready_count, 1, __ATOMIC_SEQ_CST);
	while (!__atomic_load_n(&start_flag, __ATOMIC_ACQUIRE))
		sched_yield();

	for (i = 0; i < THREAD_ITERATIONS; i++)
	{
		/* Exercise both public entry points that reach
		 * Mem_AllocTaggedInternal(): untagged Mem_Alloc and a tag with
		 * no matching island (falls through to the managed heap). */
		size_t size = 64 + (size_t)((i + w->id) & 127);
		void *p = (i & 1) ? Mem_Alloc(size)
		                  : Mem_AllocTagged(size, 7777);

		if (!p || ((uintptr_t)p & 31) != 0)
		{
			w->failed = 1;
			break;
		}

		memset(p, (int)(w->id + i), 16);
		Mem_Free(p);
	}

	return NULL;
}

int
main(void)
{
	pthread_t threads[2];
	worker_arg args[2] = { { 0, 0 }, { 1, 0 } };
	int i;

	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(4) });

	printf("========== ramcast Multithread Alloc Test ==========\n");

	if (!Mem_IsReady())
	{
		printf("  FAIL: Mem_Init failed\n");
		return 1;
	}

	for (i = 0; i < 2; i++)
	{
		int rc = pthread_create(&threads[i], NULL, alloc_worker, &args[i]);
		if (rc != 0)
		{
			printf("  FAIL: pthread_create(%d) = %d\n", i, rc);
			return 1;
		}
	}

	while (__atomic_load_n(&ready_count, __ATOMIC_ACQUIRE) < 2)
		sched_yield();
	__atomic_store_n(&start_flag, 1, __ATOMIC_RELEASE);

	/* Direct-run safety net: the test harness already enforces a 5 s
	 * timeout, but a leaked lock would otherwise hang a manual run. */
	alarm(4);
	for (i = 0; i < 2; i++)
	{
		int rc = pthread_join(threads[i], NULL);
		if (rc != 0)
		{
			printf("  FAIL: pthread_join(%d) = %d\n", i, rc);
			alarm(0);
			return 1;
		}
	}
	alarm(0);

	if (args[0].failed || args[1].failed)
	{
		printf("  FAIL: allocation failed or misaligned\n");
		return 1;
	}

	printf("  OK (%d allocations per thread, both public entry points)\n",
		THREAD_ITERATIONS);

	/* The lock must be free after all worker allocations returned:
	 * a fresh allocation from the main thread must complete. */
	void *p = Mem_Alloc(128);
	if (!p)
	{
		printf("  FAIL: post-join allocation returned NULL\n");
		return 1;
	}
	Mem_Free(p);

	printf("MT THREAD TEST PASSED!\n");
	return 0;
}
