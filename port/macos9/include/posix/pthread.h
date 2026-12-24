/*
PTHREAD.H

The POSIX threads the platform layer uses, over threads that give way to each
other (port/macos9/src/threads.c): Mac OS 9's Thread Manager's, which only
change where a program lets them. Nothing here is atomic because nothing
needs to be. The names are the program's own (coop_), so that a C library
with threads of its own (the bench's) keeps them.
*/

#ifndef __HALO_MACOS9_PTHREAD_H
#define __HALO_MACOS9_PTHREAD_H

/* (the C library's own types of these names, before the names are taken) */
#include <sys/types.h>
#include <signal.h>
#include <time.h>

#ifdef macintosh
/* (port/macos9/src/system.c: the toolchain's C library has none) */
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME ((clockid_t)1)
#endif
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC ((clockid_t)4)
#endif
int clock_gettime(clockid_t clock, struct timespec *now);
#endif

struct coop_thread;
typedef struct coop_thread *coop_thread_t;

typedef struct
{
	coop_thread_t owner;
	int count;
	int recursive;
} coop_mutex_t;

typedef struct
{
	/* rises with each broadcast; signals wake the threads that have waited
	the longest */
	unsigned long broadcasts;
	unsigned long next_ticket, served;
} coop_cond_t;

typedef struct
{
	unsigned long stack_size;
} coop_attr_t;

typedef struct
{
	int recursive;
} coop_mutexattr_t;

typedef int coop_once_t;

int coop_create(coop_thread_t *thread, const coop_attr_t *attributes, void *(*start)(void *), void *argument);
int coop_join(coop_thread_t thread, void **result);
int coop_detach(coop_thread_t thread);
coop_thread_t coop_self(void);
/* the other threads' turn, and back */
void coop_yield(void);
int coop_mutex_init(coop_mutex_t *mutex, const coop_mutexattr_t *attributes);
int coop_mutex_lock(coop_mutex_t *mutex);
int coop_mutex_trylock(coop_mutex_t *mutex);
int coop_mutex_unlock(coop_mutex_t *mutex);
int coop_cond_init(coop_cond_t *condition, const void *attributes);
int coop_cond_wait(coop_cond_t *condition, coop_mutex_t *mutex);
int coop_cond_timedwait(coop_cond_t *condition, coop_mutex_t *mutex, const struct timespec *deadline);
int coop_cond_signal(coop_cond_t *condition);
int coop_cond_broadcast(coop_cond_t *condition);
int coop_once(coop_once_t *once, void (*routine)(void));

#define pthread_t coop_thread_t
#define pthread_mutex_t coop_mutex_t
#define pthread_cond_t coop_cond_t
#define pthread_attr_t coop_attr_t
#define pthread_mutexattr_t coop_mutexattr_t
#define pthread_once_t coop_once_t
#undef PTHREAD_MUTEX_INITIALIZER
#undef PTHREAD_COND_INITIALIZER
#undef PTHREAD_ONCE_INIT
#undef PTHREAD_MUTEX_RECURSIVE
#undef PTHREAD_CREATE_DETACHED
#define PTHREAD_MUTEX_INITIALIZER { 0, 0, 0 }
#define PTHREAD_COND_INITIALIZER { 0, 0, 0 }
#define PTHREAD_ONCE_INIT 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_CREATE_DETACHED 1

#define pthread_create coop_create
#define pthread_join coop_join
#define pthread_detach coop_detach
#define pthread_self coop_self
#define pthread_equal(a, b) ((a) == (b))
#define pthread_mutex_init coop_mutex_init
#define pthread_mutex_destroy(mutex) ((void)(mutex), 0)
#define pthread_mutex_lock coop_mutex_lock
#define pthread_mutex_trylock coop_mutex_trylock
#define pthread_mutex_unlock coop_mutex_unlock
#define pthread_cond_init coop_cond_init
#define pthread_cond_destroy(condition) ((void)(condition), 0)
#define pthread_cond_wait coop_cond_wait
#define pthread_cond_timedwait coop_cond_timedwait
#define pthread_cond_signal coop_cond_signal
#define pthread_cond_broadcast coop_cond_broadcast
#define pthread_once coop_once
#define pthread_attr_init(attributes) ((attributes)->stack_size = 0, 0)
#define pthread_attr_destroy(attributes) ((void)(attributes), 0)
#define pthread_attr_setdetachstate(attributes, state) ((void)(attributes), (void)(state), 0)
#define pthread_attr_setstacksize(attributes, size) ((attributes)->stack_size = (size), 0)
#define pthread_mutexattr_init(attributes) ((attributes)->recursive = 0, 0)
#define pthread_mutexattr_destroy(attributes) ((void)(attributes), 0)
#define pthread_mutexattr_settype(attributes, type) ((attributes)->recursive = (type) == PTHREAD_MUTEX_RECURSIVE, 0)

#endif /* __HALO_MACOS9_PTHREAD_H */
