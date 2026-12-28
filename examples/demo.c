#include <stdio.h>
#include <string.h>
#include <ramcast/ramcast.h>

#ifdef PLATFORM_DREAMCAST
#include "../tests/dreamcast/screen.h"
#define printf tprintf
#endif

/* Application-defined tags for grouping islands and allocations. */
enum {
	TAG_WORLD = RC_TAG_USER_BASE + 1,
	TAG_TEMPORARY,
	TAG_SECRET,
	TAG_ASSETS,
	TAG_TEX_WALL,
	TAG_MODEL_PLAYER,
	TAG_SFX_JUMP,
	TAG_STREAM,
};

int main(void) {
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("=== ramcast Demo ===\n\n");

	/* Init — auto-size pool, 1MB managed heap */
	Mem_Init(&(MemConfig){ .heap_size = RAMCAST_MB(1) });

	/* Islands */
	ramcast_island_t world = Mem_CreateIsland("World", RAMCAST_MB(2), TAG_WORLD, RAMCAST_ISL_STATIC);
	Mem_CreateIsland("Temporary", RAMCAST_KB(512), TAG_TEMPORARY, RAMCAST_ISL_TRANSIENT);
	printf("Islands created.\n");

	/* Island alloc + SQ zero */
	void *map = Mem_IslandAlloc(world, RAMCAST_MB(1));
	Mem_ZeroSQ(map, RAMCAST_MB(1));
	printf("Map data: 1MB zeroed via Store Queue.\n");

	/* Island alloc + SQ copy */
	void *backup = Mem_IslandAlloc(world, RAMCAST_MB(1));
	Mem_CopySQ(backup, map, RAMCAST_MB(1));
	printf("Map backed up via SQ copy.\n");

	/* Managed heap */
	int *arr = Mem_Alloc(10 * sizeof(int));
	for (int i = 0; i < 10; i++) arr[i] = i * i;
	int *bigger = Mem_Realloc(arr, 20 * sizeof(int));
	printf("Managed heap: realloc'd array, arr[5]=%d.\n", bigger[5]);

	Mem_Free(bigger);

	/* Tagged alloc + bulk erase */
	void *secret = Mem_AllocTagged(256, TAG_SECRET);
	memcpy(secret, "sensitive data", 14);
	Mem_EraseTag(TAG_SECRET);
	printf("Tagged block: allocated, written, erased via SQ.\n");

	/* Guard check */
	Mem_CheckAllGuards();

	/* --- Buffer API --- */
	ramcast_island_t assets = Mem_CreateIsland("Assets", RAMCAST_MB(2), TAG_ASSETS, RAMCAST_ISL_STATIC);

	/* STATIC buffers: island-backed, fixed-size */
	ramcast_buffer_t tex = Mem_BufferCreate(assets, "wall_tex", RAMCAST_KB(512), TAG_TEX_WALL);
	ramcast_buffer_t mdl = Mem_BufferCreate(assets, "player_mdl", RAMCAST_KB(256), TAG_MODEL_PLAYER);
	ramcast_buffer_t snd = Mem_BufferCreate(assets, "jump_sfx", RAMCAST_KB(64), TAG_SFX_JUMP);
	printf("Buffers created: %s (%zuB), %s (%zuB), %s (%zuB)\n",
		Mem_BufferName(tex), Mem_BufferSize(tex),
		Mem_BufferName(mdl), Mem_BufferSize(mdl),
		Mem_BufferName(snd), Mem_BufferSize(snd));

	/* Load data and zero */
	uint8_t flat_tex[1024];
	memset(flat_tex, 0x77, sizeof(flat_tex));
	Mem_BufferLoad(tex, flat_tex, sizeof(flat_tex));
	printf("Loaded %zu bytes into texture buffer.\n", sizeof(flat_tex));

	/* Walk all buffers */
	printf("Buffers in 'Assets' island (%d):\n", Mem_BufferCount(assets));
	ramcast_buffer_t cur = Mem_BufferFirst(assets);
	while (cur) {
		printf("  [%s] tag=%d size=%s\n", Mem_BufferName(cur),
			Mem_BufferTag(cur), mem_format_size(Mem_BufferSize(cur)));
		cur = Mem_BufferNext(cur);
	}

	/* Find by name */
	ramcast_buffer_t found = Mem_BufferFind(assets, "jump_sfx");
	if (found)
		printf("Found buffer '%s', size=%zu\n", Mem_BufferName(found),
			Mem_BufferSize(found));

	/* Resize last buffer (grows) */
	Mem_BufferResize(snd, RAMCAST_KB(128));
	printf("Resized last buffer to %zu bytes.\n", Mem_BufferSize(snd));

	/* Lock island to freeze it against further mutations */
	Mem_IslandLock(assets);
	printf("Assets island locked.\n");

	/* DYNAMIC buffer on managed heap */
	ramcast_buffer_t dyn = Mem_BufferCreateDynamic("stream_data",
		RAMCAST_KB(32), RAMCAST_MB(1), TAG_STREAM);
	printf("DYNAMIC buffer: %s, size=%zu, max=%s\n",
		Mem_BufferName(dyn), Mem_BufferSize(dyn),
		dyn->max_size ? mem_format_size(dyn->max_size) : "none");

	Mem_BufferResize(dyn, RAMCAST_KB(64));
	printf("DYNAMIC buffer resized to %zu.\n", Mem_BufferSize(dyn));

	Mem_DumpAllBuffers();

	/* Dump snapshot (debug companion only) */
	Mem_DebugSnapshot("/tmp/ramcast_demo_snapshot.rcdump");

	/* Stats */
	Mem_Stats(stdout, 0);

	printf("\n=== Demo OK ===\n");
#ifdef PLATFORM_LINUX
	return 0;
#elif defined(PLATFORM_DREAMCAST)
	screen_verdict(1, "demo");
	screen_halt();
	return 0;
#else
	while (1);
#endif
}
