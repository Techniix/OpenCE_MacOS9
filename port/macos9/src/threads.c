/*
THREADS.C

port/macos9/include/posix/pthread.h: threads that give way to each other.

A thread runs until it waits (for a lock, a condition, a time, or
coop_yield's callers: Sleep, the frame's end), and a wait is a loop that
gives the others their turn. On Mac OS 9 the threads are the Thread
Manager's. Elsewhere they are ucontext's, which is how
port/macos9/tools/bench_game.py tries this file with the whole game.
*/

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "pthread.h"

struct coop_thread
{
	void *(*start)(void *);
	void *argument;
	void *result;
	int finished, detached;
	struct coop_thread *next;
#ifdef macintosh
	unsigned long identifier;
#else
	void *context;
#endif
};

static struct coop_thread main_thread;
static struct coop_thread *current = &main_thread;

enum
{
	/* (the Xbox's threads' 64 KB, and what the platform layer's own put on
	theirs) */
	MINIMUM_STACK_SIZE = 0x20000,
	MAXIMUM_STACK_SIZE = 0x40000,
};

#ifdef macintosh

/* ---------- the Thread Manager (Threads.h, which the toolchain's headers
leave out) */

typedef unsigned long ThreadID;
typedef void *(*ThreadEntryProcPtr)(void *argument);

enum
{
	kCooperativeThread = 1,
	kAnyThreadID = 1,
	kNewSuspend = 1,
	kUsePremadeThread = 2,
	kCreateIfNeeded = 4,
	kFPUNotNeeded = 8,
};

extern pascal short NewThread(unsigned long style, ThreadEntryProcPtr entry, void *argument, long stack_size,
	unsigned long options, void **result, ThreadID *identifier);
extern pascal short YieldToThread(ThreadID identifier);
extern pascal short YieldToAnyThread(void);

static void *thread_main(void *argument)
{
	struct coop_thread *thread = argument;

	current = thread;
	thread->result = thread->start(thread->argument);
	thread->finished = 1;
	if (thread->detached)
		free(thread);
	current = NULL;
	return NULL;
}

static int thread_begin(struct coop_thread *thread, unsigned long stack_size)
{
	return NewThread(kCooperativeThread, thread_main, thread, (long)stack_size, kCreateIfNeeded, NULL,
		&thread->identifier) == 0;
}

void coop_yield(void)
{
	struct coop_thread *self = current;

	YieldToAnyThread();
	current = self;
}

#else

/* ---------- ucontext */

#include <sched.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

static ucontext_t main_context;
static struct coop_thread *threads;
static struct coop_thread *finished_thread;

static void *context_of(struct coop_thread *thread)
{
	return thread == &main_thread ? &main_context : thread->context;
}

/* the thread after this one: the others in turn, then the main one */
static struct coop_thread *next_thread(void)
{
	struct coop_thread *thread = current == &main_thread ? threads : current->next;

	while (thread && thread->finished)
		thread = thread->next;
	return thread ? thread : &main_thread;
}

static void switch_to(struct coop_thread *thread)
{
	struct coop_thread *self = current;

	if (thread == self)
		return;
	current = thread;
	swapcontext(context_of(self), context_of(thread));
	current = self;
}

static void thread_main(void)
{
	current->result = current->start(current->argument);
	current->finished = 1;
	finished_thread = current;
	for (;;)
		switch_to(next_thread());
}

/* (SDL's sound runs on a real thread here, which must not take the turn of
one of these: Mac OS 9 has none such) */
static int thread_foreign(void)
{
	return syscall(SYS_gettid) != getpid();
}

static int thread_begin(struct coop_thread *thread, unsigned long stack_size)
{
	ucontext_t *context = calloc(1, sizeof(*context));

	getcontext(context);
	context->uc_stack.ss_sp = malloc(stack_size);
	context->uc_stack.ss_size = stack_size;
	context->uc_link = NULL;
	makecontext(context, thread_main, 0);
	thread->context = context;
	thread->next = threads;
	threads = thread;
	return 1;
}

void coop_yield(void)
{
	if (thread_foreign())
		usleep(200);
	else
		switch_to(next_thread());
}

#endif

/* ---------- threads */

int coop_create(coop_thread_t *thread, const coop_attr_t *attributes, void *(*start)(void *), void *argument)
{
	unsigned long stack_size = attributes ? attributes->stack_size : 0;
	struct coop_thread *created = calloc(1, sizeof(*created));

	if (!created)
		return ENOMEM;
	created->start = start;
	created->argument = argument;
	if (stack_size < MINIMUM_STACK_SIZE)
		stack_size = MINIMUM_STACK_SIZE;
	if (stack_size > MAXIMUM_STACK_SIZE)
		stack_size = MAXIMUM_STACK_SIZE;
	if (!thread_begin(created, stack_size))
	{
		free(created);
		return EAGAIN;
	}
	if (thread)
		*thread = created;
	return 0;
}

int coop_join(coop_thread_t thread, void **result)
{
	while (!thread->finished)
		coop_yield();
	if (result)
		*result = thread->result;
	return 0;
}

int coop_detach(coop_thread_t thread)
{
	thread->detached = 1;
	return 0;
}

coop_thread_t coop_self(void)
{
	return current;
}

/* ---------- time */

int coop_sleep_until(clockid_t clock, const struct timespec *deadline)
{
	struct timespec now;

	do
	{
		coop_yield();
		clock_gettime(clock, &now);
	}
	while (now.tv_sec < deadline->tv_sec || (now.tv_sec == deadline->tv_sec && now.tv_nsec < deadline->tv_nsec));
	return 0;
}

int coop_nanosleep(const struct timespec *duration, struct timespec *remaining)
{
	struct timespec deadline;

	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_sec += duration->tv_sec;
	deadline.tv_nsec += duration->tv_nsec;
	if (deadline.tv_nsec >= 1000000000L)
	{
		deadline.tv_nsec -= 1000000000L;
		deadline.tv_sec++;
	}
	if (remaining)
		remaining->tv_sec = remaining->tv_nsec = 0;
	return coop_sleep_until(CLOCK_MONOTONIC, &deadline);
}

#ifndef macintosh
/* (SDL's waits, which give the others their turn in port/retro_sdl) */
void __wrap_SDL_DelayPrecise(unsigned long long nanoseconds)
{
	struct timespec duration;

	duration.tv_sec = nanoseconds / 1000000000ULL;
	duration.tv_nsec = nanoseconds % 1000000000ULL;
	coop_nanosleep(&duration, NULL);
}

void __wrap_SDL_Delay(unsigned int milliseconds)
{
	__wrap_SDL_DelayPrecise(milliseconds * 1000000ULL);
}
#endif

/* ---------- locks */

int coop_mutex_init(coop_mutex_t *mutex, const coop_mutexattr_t *attributes)
{
	memset(mutex, 0, sizeof(*mutex));
	mutex->recursive = attributes && attributes->recursive;
	return 0;
}

int coop_mutex_trylock(coop_mutex_t *mutex)
{
	if (mutex->count && !(mutex->recursive && mutex->owner == current))
		return EBUSY;
	mutex->owner = current;
	mutex->count++;
	return 0;
}

int coop_mutex_lock(coop_mutex_t *mutex)
{
	while (coop_mutex_trylock(mutex) != 0)
		coop_yield();
	return 0;
}

int coop_mutex_unlock(coop_mutex_t *mutex)
{
	if (mutex->count && !--mutex->count)
		mutex->owner = NULL;
	return 0;
}

/* ---------- conditions */

int coop_cond_init(coop_cond_t *condition, const void *attributes)
{
	(void)attributes;
	memset(condition, 0, sizeof(*condition));
	return 0;
}

int coop_cond_timedwait(coop_cond_t *condition, coop_mutex_t *mutex, const struct timespec *deadline)
{
	unsigned long broadcasts = condition->broadcasts;
	unsigned long ticket = condition->next_ticket++;
	int result = 0;

	coop_mutex_unlock(mutex);
	for (;;)
	{
		struct timespec now;

		coop_yield();
		if (condition->broadcasts != broadcasts || (long)(condition->served - ticket) > 0)
			break;
		if (!deadline)
			continue;
		clock_gettime(CLOCK_REALTIME, &now);
		if (now.tv_sec > deadline->tv_sec || (now.tv_sec == deadline->tv_sec && now.tv_nsec >= deadline->tv_nsec))
		{
			result = ETIMEDOUT;
			break;
		}
	}
	coop_mutex_lock(mutex);
	return result;
}

int coop_cond_wait(coop_cond_t *condition, coop_mutex_t *mutex)
{
	return coop_cond_timedwait(condition, mutex, NULL);
}

int coop_cond_signal(coop_cond_t *condition)
{
	if (condition->served != condition->next_ticket)
		condition->served++;
	return 0;
}

int coop_cond_broadcast(coop_cond_t *condition)
{
	condition->broadcasts++;
	condition->served = condition->next_ticket;
	return 0;
}

int coop_once(coop_once_t *once, void (*routine)(void))
{
	if (!*once)
	{
		*once = 1;
		routine();
	}
	return 0;
}
