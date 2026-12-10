#include <ramcast/ramcast.h>
#include <pthread.h>

#include "mutex.h"

extern pthread_mutex_t managed_mutex;

/* Initialize exactly once. Mem_Init may be reached from auto-init
 * paths, and pthread_mutex_init on an already-initialized (or worse,
 * currently locked) mutex is undefined behavior. */
static pthread_once_t mutex_once = PTHREAD_ONCE_INIT;

static void linux_mutex_init_once(void) {
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&managed_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
}

void linux_mutex_init(void) {
	pthread_once(&mutex_once, linux_mutex_init_once);
}
