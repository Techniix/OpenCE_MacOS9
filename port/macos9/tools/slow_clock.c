/*
SLOW_CLOCK.C

A clock that runs slower than the real one, for bench_game.py's builds:
BENCH_CLOCK=0.25 is a quarter of its speed. A game over the network goes by
the clock, and an emulated processor may not keep up with it; with every
copy's as slow as the slowest needs, what the builds do can be compared.
*/

#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

/* (the C library's own names for them where a time is 64 bits) */
#define REAL __real___clock_gettime64
#define WRAP __wrap___clock_gettime64
#define WRAP_DAY __wrap___gettimeofday64

int REAL(clockid_t clock, struct timespec *now);

int WRAP(clockid_t clock, struct timespec *now)
{
	static double rate;
	static struct timespec began[16];
	int result = REAL(clock, now);
	long long passed;

	if (!rate)
	{
		const char *setting = getenv("BENCH_CLOCK");

		rate = setting ? atof(setting) : 1.0;
		if (!(rate > 0.0))
			rate = 1.0;
	}
	if (result || rate == 1.0 || (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC && clock != CLOCK_MONOTONIC_RAW))
		return result;
	if (!began[clock].tv_sec)
		began[clock] = *now;
	passed = (long long)(((now->tv_sec - began[clock].tv_sec) * 1000000000LL + now->tv_nsec - began[clock].tv_nsec) * rate);
	passed += began[clock].tv_nsec;
	now->tv_sec = began[clock].tv_sec + (time_t)(passed / 1000000000LL);
	now->tv_nsec = (long)(passed % 1000000000LL);
	return 0;
}

int WRAP_DAY(struct timeval *now, void *zone)
{
	struct timespec time;

	(void)zone;
	WRAP(CLOCK_REALTIME, &time);
	now->tv_sec = time.tv_sec;
	now->tv_usec = time.tv_nsec / 1000;
	return 0;
}

/* (and those of code built with times of 32) */
int __wrap_clock_gettime(clockid_t clock, long now[2])
{
	struct timespec time;
	int result = WRAP(clock, &time);

	now[0] = (long)time.tv_sec;
	now[1] = (long)time.tv_nsec;
	return result;
}

int __wrap_gettimeofday(long now[2], void *zone)
{
	struct timeval time;

	WRAP_DAY(&time, zone);
	now[0] = (long)time.tv_sec;
	now[1] = (long)time.tv_usec;
	return 0;
}
