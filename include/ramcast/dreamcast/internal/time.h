#ifndef RAMCAST_DREAMCAST_TIME_H
#define RAMCAST_DREAMCAST_TIME_H

#include <arch/timer.h>

#define RAMCAST_GETTIME() timer_ns_gettime64()

#endif /* RAMCAST_DREAMCAST_TIME_H */
