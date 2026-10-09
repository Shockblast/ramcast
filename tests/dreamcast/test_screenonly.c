/* test_screenonly.c — Video-only check (screen helper, no ramcast).
 *
 * Answers: does vid_set_mode + bfont work under Dreamshell? If hello
 * runs but this freezes black, the video path is the problem. If this
 * shows text, video is fine and the crash is inside ramcast init/alloc.
 */
#include <stdio.h>

#ifdef PLATFORM_DREAMCAST
#include "screen.h"
#define printf tprintf
#endif

int main(void)
{
#ifdef PLATFORM_DREAMCAST
	screen_init();
#endif
	printf("SCREENONLY: if you read this, video works\n");
	printf("SCREENONLY: second line, colors follow\n");
	printf("\033[32mSCREENONLY: green line\033[0m\n");
#ifdef PLATFORM_DREAMCAST
	screen_verdict(1, "test_screenonly");
	screen_halt();
#else
	while (1);
#endif
	return 0;
}
