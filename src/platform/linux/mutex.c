#include <ramcast/ramcast.h>
#include <pthread.h>

#include "mutex.h"

extern pthread_mutex_t managed_mutex;

void linux_mutex_init(void) {
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&managed_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
}