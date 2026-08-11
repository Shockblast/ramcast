/*
 * test_ramcast_client.c - Minimal instrumented app to test the remote IPC
 * monitor (RAMView). Link against the debug companion (weak/strong).
 *
 * Usage: test_ramcast_client [socket_path]
 *   - socket_path: af_unix socket path (default /tmp/ramcast_test.sock)
 *   - Initializes ramcast + debug companion, starts the IPC server and
 *     generates controlled load (allocs, a leak, and event traffic) while
 *     serving connections.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ramcast/ramcast.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void *leaked_ptr = NULL;

int main(int argc, char **argv)
{
	const char *sock = (argc > 1) ? argv[1] : "/tmp/ramcast_test.sock";
	char path[PATH_MAX];
	strncpy(path, sock, sizeof(path) - 1);
	path[sizeof(path) - 1] = '\0';

	printf("[client] ramcast init...\n");
	Mem_Init(NULL);

	printf("[client] starting IPC server @ %s\n", path);
	if (Mem_DebugServerStartUnix(path) != 0) {
		fprintf(stderr, "[client] ERROR: server start failed\n");
		return 1;
	}

	/* Load: varied allocs + intentional leak. */
	printf("[client] generating memory load...\n");
	{
		ramcast_island_t isl = Mem_CreateIsland("test", 1024 * 64, RC_TAG_SYSTEM, RAMCAST_ISL_TRANSIENT);
		if (isl) {
			void *a = Mem_AllocTagged(64, RC_TAG_ENTITIES);
			void *b = Mem_AllocTagged(256, RC_TAG_ENTITIES);
			ramcast_buffer_t fr = Mem_BufferCreate(isl, "frame_buf", 4096, RC_TAG_SYSTEM);
			(void)a; (void)b; (void)fr;
			Mem_Free(a);
			if (fr) {
				/* Named regions (and a nested one) inside the buffer. */
				ramcast_region_t sub = Mem_RegionCreate(isl, "subpart",
					Mem_BufferData(fr), 2048, RC_TAG_SYSTEM);
				if (sub) {
					Mem_RegionCommit(Mem_BufferData(fr), 1400);
					ramcast_region_t leaf = Mem_RegionCreate(isl,
						"leafpart", (uint8_t *)Mem_BufferData(fr) + 256,
						1024, RC_TAG_SYSTEM);
					if (leaf)
						Mem_RegionCommit((uint8_t *)Mem_BufferData(fr) + 256, 900);
				}
			}
		}
		/* Deliberately unfreed leak (for the leak report). */
		leaked_ptr = Mem_AllocTagged(128, RC_TAG_ENTITIES);
	}

	/* Serve until killed. The server runs on its own thread. */
	printf("[client] serving IPC. pid=%d\n", (int)getpid());
	printf("[client] connect with RAMView or: socat - UNIX-CONNECT:%s\n", path);
	fflush(stdout);

	for (;;) {
		sleep(1);
		/* Keep some event traffic flowing. */
		void *t = Mem_AllocTagged(32, RC_TAG_NONE);
		if (t) Mem_Free(t);
	}

	(void)leaked_ptr;
	return 0;
}