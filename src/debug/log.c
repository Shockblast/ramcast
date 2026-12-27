#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ramcast/ramcast.h>
#include "debug_internal.h"

static FILE *debug_log_stream = NULL;
static char debug_log_stream_path[256] = {0};

void debug_log_write(int level, const char *file, int line,
                     const char *fmt, ...)
{
	if (level > debug_log_level) return;

	char buf[512];
	int off = 0;

	switch (level) {
	case RC_DBG_ERROR: off += snprintf(buf + off, sizeof(buf) - off, "[ERROR] "); break;
	case RC_DBG_WARN:  off += snprintf(buf + off, sizeof(buf) - off, "[WARN ] "); break;
	case RC_DBG_INFO:  off += snprintf(buf + off, sizeof(buf) - off, "[INFO ] "); break;
	case RC_DBG_TRACE: off += snprintf(buf + off, sizeof(buf) - off, "[TRACE] "); break;
	default: break;
	}

	va_list args;
	va_start(args, fmt);
	off += vsnprintf(buf + off, sizeof(buf) - off, fmt, args);
	va_end(args);

	/* vsnprintf returns the would-be length: clamp BEFORE using
	 * off as an index again, or sizeof-off underflows. */
	if (off < 0 || off >= (int)sizeof(buf) - 2)
		off = sizeof(buf) - 2;

	if (file) {
		off += snprintf(buf + off, sizeof(buf) - off, "  [%s:%d]", file, line);
	}

	if (off >= (int)sizeof(buf) - 2)
		off = sizeof(buf) - 2;
	buf[off++] = '\n';
	buf[off] = '\0';

	debug_log_raw(buf);
}

void debug_log_raw(const char *msg) {
	if (debug_log_output & RC_DBG_OUT_SERIAL) {
		RAMCAST_PRINTF("%s", msg);
	}

	if ((debug_log_output & RC_DBG_OUT_FILE) && debug_log_filepath) {
		if (!debug_log_stream ||
		    strncmp(debug_log_stream_path, debug_log_filepath,
		            sizeof(debug_log_stream_path) - 1) != 0) {
			if (debug_log_stream) {
				fclose(debug_log_stream);
				debug_log_stream = NULL;
			}
			debug_log_stream = fopen(debug_log_filepath, "a");
			if (debug_log_stream) {
				strncpy(debug_log_stream_path, debug_log_filepath,
				        sizeof(debug_log_stream_path) - 1);
				debug_log_stream_path[sizeof(debug_log_stream_path) - 1] = '\0';
			} else {
				debug_log_stream_path[0] = '\0';
			}
		}
		if (debug_log_stream) {
			fputs(msg, debug_log_stream);
			fflush(debug_log_stream);
		}
	}

	if (debug_log_callback) {
		debug_log_callback(0, msg);
	}
}

void ramcast_debug_log(int level, const char *file, int line,
                       const char *fmt, ...)
{
	if (level > debug_log_level) return;

	char buf[512];
	int off = 0;

	switch (level) {
	case RC_DBG_ERROR: off += snprintf(buf + off, sizeof(buf) - off, "[ERROR] "); break;
	case RC_DBG_WARN:  off += snprintf(buf + off, sizeof(buf) - off, "[WARN ] "); break;
	case RC_DBG_INFO:  off += snprintf(buf + off, sizeof(buf) - off, "[INFO ] "); break;
	case RC_DBG_TRACE: off += snprintf(buf + off, sizeof(buf) - off, "[TRACE] "); break;
	default: break;
	}

	va_list args;
	va_start(args, fmt);
	off += vsnprintf(buf + off, sizeof(buf) - off, fmt, args);
	va_end(args);

	if (off < 0 || off >= (int)sizeof(buf) - 2)
		off = sizeof(buf) - 2;

	if (file) {
		off += snprintf(buf + off, sizeof(buf) - off, "  [%s:%d]", file, line);
	}

	if (off >= (int)sizeof(buf) - 2)
		off = sizeof(buf) - 2;
	buf[off++] = '\n';
	buf[off] = '\0';

	debug_log_raw(buf);
}

void ramcast_debug_panic(const char *file, int line, const char *msg) {
	debug_log_write(RC_DBG_ERROR, file, line, "PANIC: %s", msg);
	debug_crash_write("ramcast_debug_panic");
	abort();
}

void debug_log_close(void) {
	if (debug_log_stream) {
		fclose(debug_log_stream);
		debug_log_stream = NULL;
	}
	debug_log_stream_path[0] = '\0';
}
