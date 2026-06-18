#ifndef RAMCAST_LINUX_LOCK_H
#define RAMCAST_LINUX_LOCK_H

#include <pthread.h>
#include <stdbool.h>

extern pthread_mutex_t managed_mutex;

#define RAMCAST_LOCK()   pthread_mutex_lock(&managed_mutex)
#define RAMCAST_UNLOCK() pthread_mutex_unlock(&managed_mutex)

#endif /* RAMCAST_LINUX_LOCK_H */
