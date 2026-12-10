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

#define TSCR_USABLE_ROWS (TSCR_ROWS - TSCR_TOP_ROWS - TSCR_BOT_ROWS)
static char scr_lines[TSCR_USABLE_ROWS][TSCR_COLS + 1];
static uint32_t scr_colors[TSCR_USABLE_ROWS];
static int scr_count = 0;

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
	scr_count = 0;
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
/* Scrolling is done on a RAM line buffer, never by memmoving VRAM:
 * block-copying the scanout framebuffer tears/corrupts rows on CRT
 * (vertical stripes, colour loss in glyphs). Lines shift in RAM
 * and the window is redrawn (one transient frame per overflow). */
static void screen_draw_row(int idx)
{
	int y = (TSCR_TOP_ROWS + idx) * TSCR_GH;
#if TSCR_MINIFONT
	/* Double-strike horizontally (+1px): thickens the 8x16
	 * minifont strokes, nearly illegible interlaced on CRT. */
	minifont_set_color((uint8_t)(((scr_colors[idx] >> 11) & 0x1f) * 255 / 31),
			   (uint8_t)(((scr_colors[idx] >> 5) & 0x3f) * 255 / 63),
			   (uint8_t)((scr_colors[idx] & 0x1f) * 255 / 31));
	minifont_draw_str((uint16_t *)vram_s + (size_t)y * TSCR_W,
			  TSCR_W, scr_lines[idx]);
	minifont_draw_str((uint16_t *)vram_s + (size_t)y * TSCR_W + 1,
			  TSCR_W, scr_lines[idx]);
#else
	bfont_draw_str_ex((uint16_t *)vram_s + (size_t)y * TSCR_W,
			  TSCR_W, scr_colors[idx], TSCR_BLACK, 16, false,
			  scr_lines[idx]);
#endif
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

	if (scr_count < TSCR_USABLE_ROWS) {
		strcpy(scr_lines[scr_count], clean);
		scr_colors[scr_count] = color;
		screen_draw_row(scr_count);
		scr_count++;
		tscr_row = TSCR_TOP_ROWS + scr_count;
	} else {
		/* Shift lines in RAM (never memmove VRAM: that tears on
		 * CRT scanout), clear the window and redraw it. One
		 * transient frame per overflow line is acceptable. */
		memmove(scr_lines[0], scr_lines[1],
		        sizeof(scr_lines) - sizeof(scr_lines[0]));
		memmove(&scr_colors[0], &scr_colors[1],
		        sizeof(scr_colors) - sizeof(scr_colors[0]));
		strcpy(scr_lines[TSCR_USABLE_ROWS - 1], clean);
		scr_colors[TSCR_USABLE_ROWS - 1] = color;
		vid_waitvbl();
		memset((uint16_t *)vram_s + (size_t)TSCR_TOP_ROWS * TSCR_GH * TSCR_W, 0,
		       (size_t)TSCR_USABLE_ROWS * TSCR_GH * TSCR_W * 2);
		for (int i = 0; i < TSCR_USABLE_ROWS; i++)
			screen_draw_row(i);
		tscr_row = TSCR_TOP_ROWS + TSCR_USABLE_ROWS;
	}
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
	scr_count = 0;
}

/* Reboot exits. MUST be checked before testing CONT_START alone:
 * every combo here includes START, so a START test first always
 * wins and the reboot could never trigger.
 *
 * Three ways out, because holding A+B+X+Y+START simultaneously on
 * a stock pad is physically intermittent (fingers slip; requiring
 * consecutive full frames rarely fires on hardware):
 *   1. A+B+X+Y+START  — counter decays instead of resetting,
 *      ~20 accumulated combo frames trigger.
 *   2. L+R+START      — both triggers fully pulled + START
 *      (much easier to hold: index fingers + thumb).
 *   3. START held alone for ~3 s (180 frames) — deliberate
 *      long-press, distinct from a tap.
 * Any of them call arch_reboot() (BIOS reset at 0xA0000000; with a
 * bootable loader disc/SD autoboot this returns to its menu). */
static void screen_check_reboot(cont_state_t *st, int *hold, int *start_hold)
{
	if (!st)
		return;
	int combo = ((st->buttons & CONT_RESET_BUTTONS) == CONT_RESET_BUTTONS) ||
		    ((st->buttons & CONT_START) && st->ltrig > 200 && st->rtrig > 200);
	if (combo) {
		if (++(*hold) > 20)
			arch_reboot();
	} else if (*hold > 0) {
		(*hold)--;
	}
	if (st->buttons & CONT_START) {
		if (++(*start_hold) > 180)
			arch_reboot();
	} else {
		*start_hold = 0;
	}
}

static void screen_pause(const char *what)
{
#if TSCR_PAGED
	int frames = 0;
	int reset_hold = 0;
	int start_hold = 0;

	tprintf("-- %s: START=cont --\n", what);
	for (;;) {
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			screen_check_reboot(st, &reset_hold, &start_hold);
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
			screen_check_reboot(st, &reset_hold, &start_hold);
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
	int start_hold = 0;

	tprintf("-- START=fin / L+R+START o A+B+X+Y+START = menu --");
	for (;;) {
		maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		if (dev) {
			cont_state_t *st =
				(cont_state_t *)maple_dev_status(dev);
			/* Combo BEFORE lone START (see screen_check_reboot). */
			screen_check_reboot(st, &reset_hold, &start_hold);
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
			screen_check_reboot(st, &reset_hold, &start_hold);
		}
		vid_waitvbl();
	}
}

#endif /* RAMCAST_DC_SCREEN_H */
