/*
SYSTEM.C

What the C library and the platform layer ask of Mac OS 9 that is neither a
file (files.c) nor a thread (threads.c): the clocks, the log, the settings a
program started from the Finder has no command line for, random bytes, and
the end.

What the program writes to its standard output and error goes to "Halo
Log.txt" beside it, each line kept as it is written, so that it is there
after a crash too.
*/

#include <errno.h>
#include <reent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

#include <Multiverse.h>
#include <SDL3/SDL.h>

#include "pthread.h"
#include "posix.h"

#define MAC_EPOCH 2082844800UL

struct wide_count
{
	unsigned long high, low;
};
extern pascal void Microseconds(struct wide_count *count);

/* ---------- the log */

/* port/retro_gl/src/retro_benchmark.c: the log in the benchmark's report */
void retro_benchmark_log(const char *bytes, unsigned long size);

int macos9_log_write(const void *data, unsigned long size)
{
	static short file;
	static char line[512];
	static unsigned long volume_flushed;
	const char *bytes = data;
	long count = (long)size;
	long index;

	retro_benchmark_log(data, size);
	if (!file)
	{
		HCreate(0, 0, "\pHalo Log.txt", 'ttxt', 'TEXT');
		if (HOpenDF(0, 0, "\pHalo Log.txt", fsRdWrPerm, &file) != noErr)
		{
			file = -1;
			return (int)size;
		}
		SetEOF(file, 0);
	}
	if (file < 0)
		return (int)size;
	while (count > 0)
	{
		long part = count < (long)sizeof(line) ? count : (long)sizeof(line);

		for (index = 0; index < part; index++)
			line[index] = bytes[index] == '\n' ? '\r' : bytes[index];
		FSWrite(file, &part, line);
		if (part <= 0)
			break;
		bytes += part;
		count -= part;
	}
	if (memchr(data, '\n', size))
	{
		ParamBlockRec block;

		memset(&block, 0, sizeof(block));
		block.ioParam.ioRefNum = file;
		PBFlushFileSync(&block);
		/* (the file's new length is the volume's to write: without it a
		stopped Mac forgets the last lines, which are the ones wanted. Once a
		second at the most, as it is slow) */
		if (TickCount() - volume_flushed > 60)
		{
			short volume = 0;

			GetVRefNum(file, &volume);
			FlushVol(NULL, volume);
			volume_flushed = TickCount();
		}
	}
	return (int)size;
}

/* ---------- clocks */

int clock_gettime(clockid_t clock, struct timespec *now)
{
	/* what the date is at a count of zero, in microseconds of 1970 */
	static unsigned long long date_at_zero;
	struct wide_count count;
	unsigned long long value;

	Microseconds(&count);
	value = (unsigned long long)count.high << 32 | count.low;
	if (clock != CLOCK_MONOTONIC)
	{
		if (!date_at_zero)
		{
			unsigned long seconds;

			GetDateTime(&seconds);
			date_at_zero = (unsigned long long)(seconds - MAC_EPOCH) * 1000000ULL - value;
		}
		value += date_at_zero;
	}
	now->tv_sec = (time_t)(value / 1000000ULL);
	now->tv_nsec = (long)(value % 1000000ULL) * 1000L;
	return 0;
}

int _gettimeofday_r(struct _reent *reent, struct timeval *now, void *zone)
{
	struct timespec time;

	(void)reent;
	(void)zone;
	clock_gettime(CLOCK_REALTIME, &time);
	now->tv_sec = time.tv_sec;
	now->tv_usec = time.tv_nsec / 1000;
	return 0;
}

clock_t _times_r(struct _reent *reent, struct tms *times)
{
	(void)reent;
	times->tms_utime = (clock_t)TickCount();
	times->tms_stime = times->tms_cutime = times->tms_cstime = 0;
	return times->tms_utime;
}

/* ---------- random bytes: Mac OS 9 has no source of them. The clock's
microseconds, where the mouse is and what memory is free, mixed: enough for
names and numbers that must differ, not for secrets */

static void random_bytes(void *buffer, unsigned long size)
{
	static unsigned long state;
	unsigned char *bytes = buffer;

	while (size--)
	{
		struct wide_count count;
		Point mouse;

		Microseconds(&count);
		GetMouse(&mouse);
		state ^= count.low + ((unsigned long)mouse.h << 16) + (unsigned long)mouse.v + (unsigned long)FreeMem();
		state = state * 1664525UL + 1013904223UL;
		state ^= state >> 13;
		*bytes++ = (unsigned char)(state >> 11);
	}
}

int _getentropy_r(struct _reent *reent, void *buffer, size_t size)
{
	(void)reent;
	random_bytes(buffer, size);
	return 0;
}

/* ---------- what else the platform layer calls that newlib has not */

char *getcwd(char *buffer, size_t size)
{
	(void)size;
	return strcpy(buffer, ".");
}

ssize_t readlink(const char *path, char *buffer, size_t size)
{
	(void)path;
	(void)buffer;
	(void)size;
	errno = ENOSYS;
	return -1;
}

/* (no other thread has a turn between the calls) */
ssize_t pread(int file, void *buffer, size_t size, off_t offset)
{
	off_t before = lseek(file, 0, SEEK_CUR);
	ssize_t result = lseek(file, offset, SEEK_SET) < 0 ? -1 : read(file, buffer, size);

	lseek(file, before, SEEK_SET);
	return result;
}

ssize_t pwrite(int file, const void *buffer, size_t size, off_t offset)
{
	off_t before = lseek(file, 0, SEEK_CUR);
	ssize_t result = lseek(file, offset, SEEK_SET) < 0 ? -1 : write(file, buffer, size);

	lseek(file, before, SEEK_SET);
	return result;
}

/* the memory's size and what is free of it, in pages of 4 KB (the only
numbers asked) */
long sysconf(int name)
{
	long memory = 0;

	if (name == _SC_PAGESIZE)
		return 0x1000;
	if (name == _SC_PHYS_PAGES)
	{
		Gestalt('ram ', &memory);
		return (long)((unsigned long)memory >> 12);
	}
	return (FreeMem() + TempFreeMem()) >> 12;
}

int pause(void)
{
	for (;;)
		coop_yield();
	return -1;
}

/* ---------- the process */

void macos9_screen_restore(void);
/* net_ot.c's */
void macos9_net_stop(void);
void macos9_pads_stop(void);

void _exit(int status)
{
	(void)status;
	macos9_net_stop();
	macos9_pads_stop();
	macos9_screen_restore();
	ExitToShell();
	for (;;)
		;
}

/* (abort's) */
int _kill_r(struct _reent *reent, pid_t process, int signal)
{
	(void)reent;
	(void)process;
	_exit(128 + signal);
	return 0;
}

pid_t _getpid_r(struct _reent *reent)
{
	(void)reent;
	return 1;
}

#define NONE(name, parameters) int name parameters { reent->_errno = ENOSYS; return -1; }
NONE(_fork_r, (struct _reent *reent))
NONE(_wait_r, (struct _reent *reent, int *status))
NONE(_execve_r, (struct _reent *reent, const char *path, char *const *arguments, char *const *environment))
NONE(_fcntl_r, (struct _reent *reent, int descriptor, int command, int argument))

/* QuickDraw's variables: the toolchain's library has them too, but its linker
gives those 96 bytes of the 206 they are, and QuickDraw writes the rest over the
memory after the program's */
QDGlobals qd = { { 0 }, 1 };

/* opened on a CD, the game cannot keep its settings and saved games beside
itself, and waits for ever for them */
void macos9_opengl_check(void);
/* benchmark.c's */
void macos9_benchmark_ask(void);

static void stop_on_a_locked_disk(void)
{
	static const char trial[] = "Halo Trial";
	FILE *file = fopen(trial, "w");

	if (file)
	{
		fclose(file);
		remove(trial);
		return;
	}
	if (errno != EROFS)
		return;
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Halo", "Halo cannot run from this disk: it is locked, and the game keeps "
		"its settings and saved games beside itself.\n\nDrag the OpenCE Halo folder to your hard disk, and open Halo there.", NULL);
	ExitToShell();
}

/* first of all: the Toolbox, the program's memory, and the settings that say
where its files are (beside it). It has no command line and no environment */
void macos9_system_start(void)
{
	MaxApplZone();
	MoreMasters();
	MoreMasters();
	MoreMasters();
	InitGraf(&qd.thePort);
	InitFonts();
	InitWindows();
	InitMenus();
	TEInit();
	InitDialogs(NULL);
	InitCursor();
	FlushEvents(everyEvent, 0);
	stop_on_a_locked_disk();
	macos9_opengl_check();
	macos9_benchmark_ask();
	setenv("HALO_DATA_ROOT", ".", 0);
	setenv("HALO_SAVE_ROOT", "./Saved Games", 0);
	setenv("HALO_CONFIG_FILE", "./config.toml", 0);
	/* (what needs a network that is not there yet, or memory to spare) */
	setenv("HALO_NET_ONLINE", "0", 0);
	setenv("HALO_UPDATE_AUTO", "0", 0);
	setenv("HALO_MENUS", "xbox", 0);
	setenv("HALO_HIGH_RES_HUD", "0", 0);
	setenv("HALO_HIGH_RES_TEXT", "0", 0);
}
