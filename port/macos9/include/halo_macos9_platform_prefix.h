/*
HALO_MACOS9_PLATFORM_PREFIX.H

Force-included ahead of the platform layer's units (port/linux/src) in the
Mac OS 9 build: halo_macos9_prefix.h, and the C library's waits as waits that
give the other threads their turn (port/macos9/src/threads.c).
*/

#ifndef __HALO_MACOS9_PLATFORM_PREFIX_H
#define __HALO_MACOS9_PLATFORM_PREFIX_H

#include "halo_macos9_prefix.h"
#include "posix/pthread.h"
#include <sched.h>
#include <time.h>

int coop_sleep_until(clockid_t clock, const struct timespec *deadline);
int coop_nanosleep(const struct timespec *duration, struct timespec *remaining);

#define nanosleep coop_nanosleep
/* (only ever to a time of the clock: TIMER_ABSTIME) */
#define clock_nanosleep(clock, flags, deadline, remaining) coop_sleep_until(clock, deadline)
#define sched_yield() (coop_yield(), 0)

#endif /* __HALO_MACOS9_PLATFORM_PREFIX_H */
