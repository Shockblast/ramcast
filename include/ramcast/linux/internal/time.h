#ifndef RAMCAST_LINUX_TIME_H
#define RAMCAST_LINUX_TIME_H

#include <time.h>

static RAMCAST_INLINE uint64_t platform_gettime(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

#define RAMCAST_GETTIME() platform_gettime()

#endif /* RAMCAST_LINUX_TIME_H */
