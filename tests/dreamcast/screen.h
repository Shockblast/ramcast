#ifndef RAMCAST_DC_SCREEN_H
#define RAMCAST_DC_SCREEN_H
/*
 * screen.h — On-screen test console for real Dreamcast hardware.
 *
 * Framebuffer 640x480 RGB565 + KOS minifont 8x16 (80x30 physical,
 * 80x26 usable after the overscan safe-area) or BIOS font 12x24
 * (53x20 physical, 53x16 usable; -DTSCR_MINIFONT=0). No dbgio, no FS,
 * no serial contention: safe to run from Dreamshell's filemanager. The
 * framebuffer lives in VRAM (separate from the audited main-RAM pool).
 *
 * Usage in a test (Dreamcast build only):
 *   #ifdef PLATFORM_DREAMCAST
 *   #include "dreamcast/screen.h"   // or "screen.h" from tests/dreamcast/
 *   #define printf tprintf          // mirror every printf to the screen
 *   #endif
 *   int main(void) {
 *   #ifdef PLATFORM_DREAMCAST
 *       screen_init();              // FIRST thing, before Mem_Init
 *   #endif
 *       ...
 *   #ifdef PLATFORM_DREAMCAST
 *       screen_verdict(pass, "test_x");
 *       screen_halt();              // wait START, then hold the verdict
 *   #endif
 *   }
 *
 * NOTE: library-internal output (Mem_DumpMap, Mem_Stats) still goes to
 * serial only. Keep asserts in mind: an assert abort leaves the last
 * drawn progress on screen (no verdict line).
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

#include <dc/video.h>
#include <dc/biosfont.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <arch/arch.h>

/* Font select: 1 = minifont 8x16 (80 cols x 30 rows, default — the Naomi
 * console font, designed for 640x480, ASCII-only); 0 = BIOS font 12x24
 * (53x20). Override with -DTSCR_MINIFONT=0 (e.g. CUSTOM_CFLAGS). */
#ifndef TSCR_MINIFONT
#define TSCR_MINIFONT 1
#endif

#define TSCR_W    640
#define TSCR_H    480

/* Safe area: real TVs crop ~5-10% at the edges (overscan), while the
 * emulator shows the full frame. Keep the first/last rows empty so the
 * first log line and the final verdict are never cut on hardware. */
#define TSCR_TOP_ROWS 2
#define TSCR_BOT_ROWS 2

#if TSCR_MINIFONT
#include <dc/minifont.h>
#define TSCR_GW   8
#define TSCR_GH   16
#define TSCR_COLS 80
#define TSCR_ROWS 30
#else
/* 640x480 with 12x24 BIOS glyphs: 53 cols x 20 rows. */
#define TSCR_GW   12
#define TSCR_GH   24
#define TSCR_COLS 53
#define TSCR_ROWS 20
#endif

/* RGB565 colors. Dimmed composite-friendly palette by default: dense
 * full-bright text on black shimmers on analog CRTs over composite
 * (dot crawl / banding), while the emulator stays pixel-crisp either way.
 * Pass -DTSCR_DIM_COLORS=0 for full brightness. */
#ifndef TSCR_DIM_COLORS
#define TSCR_DIM_COLORS 0
#endif
#if TSCR_DIM_COLORS
#define TSCR_WHITE  0xBDF7
#define TSCR_GREEN  0x03E0
#define TSCR_RED    0x7800
#define TSCR_YELLOW 0xBDE0
#define TSCR_CYAN   0x03EF
#else
#define TSCR_WHITE  0xffff
#define TSCR_GREEN  0x07e0
#define TSCR_RED    0xf800
#define TSCR_YELLOW 0xffe0
#define TSCR_CYAN   0x07ff
#endif
#define TSCR_BLACK  0x0000

static int tscr_row = 0;

/* Forward: screen_init reports through the dual channel. */
static void tprintf(const char *fmt, ...);

/* Init video + clear screen. Call before Mem_Init so the RAM audit sees
 * the real post-video baseline. */
static void screen_init(void)
{
	vid_set_mode(DM_640x480, PM_RGB565);
#if !TSCR_MINIFONT
	bfont_set_encoding(BFONT_CODE_ISO8859_1);
#endif
	memset((void *)vram_s, 0, (size_t)TSCR_W * TSCR_H * 2);
	tscr_row = TSCR_TOP_ROWS;
	/* Report the real mode: if Dreamshell/emulator hands us anything
	 * other than 640x480 RGB565, our hardcoded geometry is wrong and
	 * stale (blue) pixels will peek through on scroll. */
	tprintf("video: %dx%d pm=%d fb=%p\n",
		vid_mode ? (int)vid_mode->width : -1,
		vid_mode ? (int)vid_mode->height : -1,
		vid_mode ? (int)vid_mode->pm : -1,
		(void *)vram_s);
}

/* Scroll the usable window [TOP, ROWS-BOT) up by one glyph row, keeping
 * the top margin rows and bottom margin rows untouched forever. */
static void screen_scroll(void)
{
	uint16_t *v = (uint16_t *)vram_s;
	size_t usable = (size_t)(TSCR_ROWS - TSCR_TOP_ROWS - TSCR_BOT_ROWS);
	size_t rows_to_move = usable - 1;
	memmove(v + (size_t)TSCR_TOP_ROWS * TSCR_GH * TSCR_W,
		v + (size_t)(TSCR_TOP_ROWS + 1) * TSCR_GH * TSCR_W,
		rows_to_move * TSCR_GH * TSCR_W * 2);
	memset(v + (size_t)(TSCR_TOP_ROWS + rows_to_move) * TSCR_GH * TSCR_W, 0,
	       (size_t)TSCR_GH * TSCR_W * 2);
}

/* Draw one (already stripped) line. */
static void screen_line(const char *s, uint32_t color)
{
	char clean[TSCR_COLS + 1];
	int n = 0;

	while (*s && n < TSCR_COLS) {
		/* Strip ANSI CSI sequences ("ESC[...m"). */
		if (*s == '\033' && *(s + 1) == '[') {
			s += 2;
			while (*s && *s != 'm')
				s++;
			if (*s == 'm')
				s++;
			continue;
		}
		/* Western font covers <0x80; map the rest (box drawing, emoji). */
		clean[n++] = (*(unsigned char *)s < 0x80) ? *s : '?';
		s++;
	}
	clean[n] = '\0';

	if (tscr_row >= TSCR_ROWS - TSCR_BOT_ROWS) {
		/* Sync the move to vblank. The uncached VRAM memmove below
		 * takes ~2-4 frames on real HW; without sync the beam scans a
		 * half-moved framebuffer (tearing), smearing colored glyphs
		 * into full-width streaks that stay put while output flows.
		 * Starting the move in blank pins residual tearing to the top
		 * edge (inside the overscan crop). No-op cost on emulator. */
		vid_waitvbl();
		screen_scroll();
		tscr_row = TSCR_ROWS - TSCR_BOT_ROWS - 1;
	}
#if TSCR_MINIFONT
	/* Minifont takes one global RGB888 color: expand RGB565. */
	minifont_set_color((uint8_t)(((color >> 11) & 0x1f) * 255 / 31),
			   (uint8_t)(((color >> 5) & 0x3f) * 255 / 63),
			   (uint8_t)((color & 0x1f) * 255 / 31));
	minifont_draw_str((uint16_t *)vram_s + (size_t)tscr_row * TSCR_GH * TSCR_W,
			  TSCR_W, clean);
#else
	bfont_draw_str_ex((uint16_t *)vram_s + (size_t)tscr_row * TSCR_GH * TSCR_W,
			  TSCR_W, color, TSCR_BLACK, 16, false, clean);
#endif
	tscr_row++;
}

/* Pick a color from the test's own ANSI markers (else white). */
static uint32_t screen_color_for(const char *s)
{
	if (strstr(s, "[31m") || strstr(s, "FAIL") || strstr(s, "ERROR"))
		return TSCR_RED;
	if (strstr(s, "[32m") || strstr(s, "PASS"))
		return TSCR_GREEN;
	if (strstr(s, "[33m"))
		return TSCR_YELLOW;
	if (strstr(s, "[36m"))
		return TSCR_CYAN;
	return TSCR_WHITE;
}

/* Dual output: serial (printf) + screen. Handles embedded newlines;
 * blank lines advance one row. */
static void tprintf(const char *fmt, ...)
{
	char buf[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	printf("%s", buf);

	const char *p = buf;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char line[TSCR_COLS + 64];

		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = '\0';

		screen_line(line, screen_color_for(line));
		if (!nl)
			break;
		p = nl + 1;
	}
}

/* Paged output: 26 usable rows can't hold a 100+ line test.
 * screen_pause() holds each phase on screen until START (with a
 * ~10s auto-continue so emulator/CI runs without input don't hang).
 * screen_clear() restarts the final report from the top so the
 * verdict is never pushed off. Disable with -DTSCR_PAGED=0. */
#ifndef TSCR_PAGED
#define TSCR_PAGED 1
#endif
#ifndef TSCR_PAUSE_FRAMES
#define TSCR_PAUSE_FRAMES 600
#endif

static void screen_clear(void)
{
	memset((void *)vram_s, 0, (size_t)TSCR_W * TSCR_H * 2);
	tscr_row = TSCR_TOP_ROWS;
}

/* Reboot combo (A+B+X+Y+START). MUST be checked before testing
 * CONT_START alone: the combo includes START, so a START test first
 * always wins and the reboot could never trigger.
 *
 * The counter decays instead of resetting: holding all five face
 * buttons simultaneously on a stock Dreamcast pad is physically
 * intermittent (fingers slip), so requiring 30 *consecutive* full
 * frames rarely fires on hardware even though the logic is right.
 * ~20 combo frames accumulated with slow decay triggers reboot. */
static void screen_check_reboot(cont_state_t *st, int *hold)
{
	if (!st)
		return;
	if ((st->buttons & CONT_RESET_BUTTONS) == CONT_RESET_BUTTONS) {
		if (++(*hold) > 20)
			arch_reboot();
	} else if (*hold > 0) {
		(*hold)--;
	}
}

static void screen_pause(const char *what)
{
#if TSCR_PAGED
	int frames = 0;
	int reset_hold = 0;

	tprintf("-- %s: START=cont --\n", what);
	for (;;) {
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			screen_check_reboot(st, &reset_hold);
			if (st && (st->buttons & CONT_START))
				break;
		}
		vid_waitvbl();
		if (++frames > TSCR_PAUSE_FRAMES)
			return;
	}
	frames = 0;
	for (;;) {
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			screen_check_reboot(st, &reset_hold);
			if (!st || !(st->buttons & CONT_START))
				break;
		} else {
			break;
		}
		vid_waitvbl();
		if (++frames > 60)
			break;
	}
#else
	(void)what;
#endif
}

/* Final banner. `pass` != 0 draws green PASS, else red FAIL. */
static void screen_verdict(int pass, const char *what)
{
	tprintf("");
	tprintf("===========================");
	if (pass)
		tprintf("\033[32m  PASS: %s\033[0m", what);
	else
		tprintf("\033[31m  FAIL: %s\033[0m", what);
	tprintf("===========================");
}

/* Hold the verdict on screen. START ends the wait (loops holding the
 * report); holding A+B+X+Y+START ~0.5s reboots back to Dreamshell.
 * Reboot matters because .bin launches own the machine (no return path
 * to the filemanager, unlike .elf in-process exec). */
static void screen_halt(void)
{
	int reset_hold = 0;

	tprintf("-- START = fin / A+B+X+Y+START = menu --");
	for (;;) {
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			/* Combo BEFORE lone START (see screen_check_reboot). */
			screen_check_reboot(st, &reset_hold);
			if (st && (st->buttons & CONT_START))
				break;
		}
		vid_waitvbl();
	}
	for (;;) {
		/* Holding the report: the combo still reboots from here. */
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			screen_check_reboot(st, &reset_hold);
		}
		vid_waitvbl();
	}
}

#endif /* RAMCAST_DC_SCREEN_H */
