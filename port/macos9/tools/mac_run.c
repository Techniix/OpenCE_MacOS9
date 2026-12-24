/*
MAC_RUN.C

Runs the Mac OS 9 application itself (build/macos9/Halo.pef) without Mac
OS 9: a PowerPC Linux program, for qemu-ppc, that loads the code fragment and
has the Toolbox's functions it imports, as small as the program needs them,
over Linux's files. It is a test of what the Mac build has and the bench
(bench_game.py) has not: the start, files.c, system.c, threads.c, retro_sdl's
macos9.c and the compiler's own output. It is not Mac OS 9: what works here
has still to be tried there.

    python3 port/macos9/tools/mac_run.py <folder with maps> [seconds]

The Toolbox's rules that a program can trip over are kept: a file open for
writing cannot be opened for writing again nor deleted, a name has 31
characters at most, a read past the end is an error with a count, the
program's heap is its partition's (96 MB, less the program itself) and the
main stack is 1 MB. OpenGL is gl_recorder.c.

MAC_RUN_KEYS="<milliseconds>:<key code>[,...]" presses keys (Apple's codes).
*/

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <utime.h>

#include "gl_recorder.c"

#define MAC_EPOCH 2082844800U
#define PARTITION (96U << 20)
#define MAIN_STACK (1U << 20)
#define LOW(type, address) (*(volatile type *)(address))

typedef uint32_t word;

/* what a call from the Mac's side left in the registers (mac_entry) */
struct call
{
	word r[8];
	double f[13];
	/* (the caller's stack pointer) */
	word stack;
};

/* ---------- from the Mac's calling conventions to Linux's, and back

A function of the Mac's is a transition vector: its code's address and its
table of contents' (r2). The imports' code is all mac_entry, and their r2 the
import's number. */

extern char mac_entry[];
word mac_invoke(const word *vector, const word *arguments);
word host_r2, host_r13;

__asm__(
"	.text\n"
"	.globl mac_entry\n"
"mac_entry:\n"
"	mflr	0\n"
"	stw	0, 8(1)\n"
"	mr	12, 1\n"
"	stwu	1, -512(1)\n"
"	stw	13, 200(1)\n"
"	stw	3, 16(1)\n	stw	4, 20(1)\n	stw	5, 24(1)\n	stw	6, 28(1)\n"
"	stw	7, 32(1)\n	stw	8, 36(1)\n	stw	9, 40(1)\n	stw	10, 44(1)\n"
"	stfd	1, 48(1)\n	stfd	2, 56(1)\n	stfd	3, 64(1)\n	stfd	4, 72(1)\n"
"	stfd	5, 80(1)\n	stfd	6, 88(1)\n	stfd	7, 96(1)\n	stfd	8, 104(1)\n"
"	stfd	9, 112(1)\n	stfd	10, 120(1)\n	stfd	11, 128(1)\n	stfd	12, 136(1)\n"
"	stfd	13, 144(1)\n"
"	stw	12, 152(1)\n"
"	mr	3, 2\n"
"	addi	4, 1, 16\n"
"	lis	12, host_r2@ha\n	lwz	2, host_r2@l(12)\n"
"	lis	12, host_r13@ha\n	lwz	13, host_r13@l(12)\n"
"	bl	mac_call\n"
"	lwz	13, 200(1)\n"
"	addi	1, 1, 512\n"
"	lwz	0, 8(1)\n"
"	mtlr	0\n"
"	blr\n"
"	.globl mac_invoke\n"
"mac_invoke:\n"
"	mflr	0\n"
"	stw	0, 4(1)\n"
"	stwu	1, -256(1)\n"
"	stmw	13, 160(1)\n"
"	stw	2, 156(1)\n"
"	mfcr	0\n	stw	0, 152(1)\n"
"	mr	12, 3\n"
"	mr	11, 4\n"
"	lwz	3, 0(11)\n	lwz	4, 4(11)\n	lwz	5, 8(11)\n	lwz	6, 12(11)\n"
"	lwz	7, 16(11)\n	lwz	8, 20(11)\n	lwz	9, 24(11)\n	lwz	10, 28(11)\n"
"	lwz	0, 0(12)\n"
"	lwz	2, 4(12)\n"
"	mtctr	0\n"
"	bctrl\n"
"	lwz	0, 152(1)\n	mtcr	0\n"
"	lwz	2, 156(1)\n"
"	lmw	13, 160(1)\n"
"	addi	1, 1, 256\n"
"	lwz	0, 4(1)\n"
"	mtlr	0\n"
"	blr\n");

static word argument(const struct call *call, int index)
{
	return index < 8 ? call->r[index] : ((const word *)(call->stack + 24))[index];
}

static void die(const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	fprintf(stderr, "mac_run: ");
	vfprintf(stderr, format, arguments);
	fprintf(stderr, "\n");
	va_end(arguments);
	exit(3);
}

/* ---------- memory */

static unsigned long heap_size, heap_used, heap_peak, temporary_used;

struct block
{
	word size, kind;
	word unused[2];
};

static void *block_new(word size, int temporary)
{
	struct block *block;

	if (!temporary && heap_used + size + 16 > heap_size)
	{
		fprintf(stderr, "mac_run: the program's memory is full (%lu KB used, %u asked)\n", heap_used >> 10, size);
		return NULL;
	}
	block = malloc(sizeof(*block) + size);
	if (!block)
		return NULL;
	/* (a new block is not cleared, and code made in it runs, as on a Mac) */
	memset(block + 1, 0xA5, size);
	mprotect((void *)((word)block & ~0xFFFUL), ((word)block & 0xFFF) + sizeof(*block) + size,
		PROT_READ | PROT_WRITE | PROT_EXEC);
	block->size = size;
	block->kind = temporary;
	if (temporary)
		temporary_used += size;
	else if ((heap_used += size + 16) > heap_peak)
		heap_peak = heap_used;
	return block + 1;
}

static void block_free(void *pointer)
{
	struct block *block = (struct block *)pointer - 1;

	if (!pointer)
		return;
	if (block->kind)
		temporary_used -= block->size;
	else
		heap_used -= block->size + 16;
	free(block);
}

static void **handle_new(word size, int temporary)
{
	void **handle = block_new(sizeof(*handle), 0);

	if (handle && !(*handle = block_new(size, temporary)))
	{
		block_free(handle);
		handle = NULL;
	}
	return handle;
}

/* ---------- time */

static uint64_t microseconds(void)
{
	static uint64_t start;
	struct timespec now;
	uint64_t value;

	clock_gettime(CLOCK_MONOTONIC, &now);
	value = (uint64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
	if (!start)
		start = value;
	value = value - start + 60000000;
	LOW(word, 0x016A) = (word)(value * 60 / 1000000);
	LOW(word, 0x020C) = (word)time(NULL) + MAC_EPOCH;
	return value;
}

/* ---------- files */

enum
{
	dirFulErr = -33, nsvErr = -35, bdNamErr = -37, eofErr = -39, posErr = -40, tmfoErr = -42, fnfErr = -43,
	fBsyErr = -47, dupFNErr = -48, opWrErr = -49, paramErr = -50, rfNumErr = -51, wrPermErr = -61, dirNFErr = -120,
	FIRST_FOLDER = 100,
};

#define VOLUME "Macintosh HD"

static char *folders[4096];
static int folder_count;
static struct
{
	int descriptor, writes;
	char *path;
} files[64];

static word folder_number(const char *path)
{
	int index;

	for (index = 0; index < folder_count; index++)
		if (!strcmp(folders[index], path))
			return FIRST_FOLDER + index;
	if (folder_count == 4096)
		die("too many folders");
	folders[folder_count++] = strdup(path);
	return FIRST_FOLDER + index;
}

/* a name of a folder's in any case */
static int entry_find(const char *folder, const char *name, char *result)
{
	DIR *directory = opendir(folder);
	struct dirent *entry;
	int found = 0;

	while (directory && !found && (entry = readdir(directory)))
	{
		if (!strcasecmp(entry->d_name, name) && strlen(entry->d_name) <= 31)
		{
			strcpy(result, entry->d_name);
			found = 1;
		}
	}
	if (directory)
		closedir(directory);
	return found;
}

/* a Mac path as Linux's. noErr when it is there, fnfErr when only its
folder is, dirNFErr without that */
static int resolve(word folder, const unsigned char *name, char *result)
{
	char text[256], entry[256], *part = text;
	int partial;

	if (folder >= FIRST_FOLDER && folder - FIRST_FOLDER < (word)folder_count)
		strcpy(result, folders[folder - FIRST_FOLDER]);
	else if (folder == 0)
		strcpy(result, folders[0]);
	else
		return dirNFErr;
	if (!name || !name[0])
		return 0;
	memcpy(text, name + 1, name[0]);
	text[name[0]] = '\0';
	partial = text[0] == ':' || !strchr(text, ':');
	if (!partial)
	{
		part = strchr(text, ':');
		*part++ = '\0';
		if (strcasecmp(text, VOLUME))
			return nsvErr;
		strcpy(result, folders[0]);
	}
	else if (*part == ':')
		part++;
	while (*part)
	{
		char *end = strchr(part, ':');
		int last = !end || !end[1];

		if (end)
			*end = '\0';
		if (!*part)
		{
			/* (a colon more: the folder above, which is not the root's) */
			char *slash = strrchr(result, '/');

			if (slash)
				*slash = '\0';
		}
		else if (strlen(part) > 31)
			return bdNamErr;
		else if (entry_find(result, part, entry))
			strcat(strcat(result, "/"), entry);
		else
		{
			strcat(strcat(result, "/"), part);
			return last ? fnfErr : dirNFErr;
		}
		if (!end)
			break;
		part = end + 1;
	}
	return 0;
}

static int file_in_use(const char *path, int writing)
{
	int index;

	for (index = 0; index < 64; index++)
		if (files[index].path && !strcmp(files[index].path, path) && (!writing || files[index].writes))
			return 1;
	return 0;
}

static int file_open(word folder, const unsigned char *name, int permission, short *reference)
{
	char path[1024];
	int error = resolve(folder, name, path), index;
	int writes = permission != 1;
	struct stat information;

	if (error)
		return error;
	if (stat(path, &information) == 0 && S_ISDIR(information.st_mode))
		return fnfErr;
	if (writes && file_in_use(path, 1))
		return opWrErr;
	for (index = 2; index < 64 && files[index].path; index++)
		;
	if (index == 64)
		return tmfoErr;
	files[index].descriptor = open(path, writes ? O_RDWR : O_RDONLY);
	if (files[index].descriptor < 0)
		return -54;
	files[index].writes = writes;
	files[index].path = strdup(path);
	*reference = (short)index;
	return 0;
}

static int file_of(word reference)
{
	return (short)reference > 0 && (short)reference < 64 && files[(short)reference].path ?
		files[(short)reference].descriptor : -1;
}

/* parameter blocks: their fields are at the 68000's places */
#define AT(type, block, offset) (*(type *)((char *)(block) + (offset)))

static int block_result(void *block, int error)
{
	AT(short, block, 16) = (short)error;
	return error;
}

static int catalogue_get(void *block)
{
	unsigned char *name = AT(unsigned char *, block, 18);
	short index = AT(short, block, 28);
	char path[1024];
	struct stat information;
	int error;

	if (index > 0)
	{
		char names[1024][32];
		int count = 0, at;
		DIR *directory;
		struct dirent *entry;

		error = resolve(AT(word, block, 48), NULL, path);
		if (error)
			return block_result(block, error);
		directory = opendir(path);
		while (directory && (entry = readdir(directory)) && count < 1024)
			if (entry->d_name[0] != '.' && strlen(entry->d_name) <= 31)
				strcpy(names[count++], entry->d_name);
		if (directory)
			closedir(directory);
		qsort(names, count, 32, (int (*)(const void *, const void *))strcasecmp);
		if (index > count)
			return block_result(block, fnfErr);
		at = index - 1;
		strcat(strcat(path, "/"), names[at]);
		if (name)
		{
			name[0] = (unsigned char)strlen(names[at]);
			memcpy(name + 1, names[at], name[0]);
		}
	}
	else
	{
		error = resolve(AT(word, block, 48), index < 0 ? NULL : name, path);
		if (error)
			return block_result(block, error);
	}
	if (stat(path, &information) != 0)
		return block_result(block, fnfErr);
	AT(unsigned char, block, 30) = S_ISDIR(information.st_mode) ? 0x10 : information.st_mode & 0200 ? 0 : 1;
	if (S_ISDIR(information.st_mode))
		AT(word, block, 48) = folder_number(path);
	else
	{
		AT(word, block, 48) = 0x10000 + (word)information.st_ino % 100000;
		AT(word, block, 54) = (word)information.st_size;
		AT(word, block, 58) = (word)information.st_size;
	}
	AT(word, block, 72) = AT(word, block, 76) = (word)information.st_mtime + MAC_EPOCH;
	return block_result(block, 0);
}

static int catalogue_set(void *block)
{
	char path[1024];
	int error = resolve(AT(word, block, 48), AT(unsigned char *, block, 18), path);
	struct utimbuf times;

	if (!error)
	{
		times.actime = times.modtime = AT(word, block, 76) - MAC_EPOCH;
		utime(path, &times);
	}
	return block_result(block, error);
}

static int catalogue_move(void *block)
{
	char from[1024], to[1024];
	int error = resolve(AT(word, block, 48), AT(unsigned char *, block, 18), from);

	if (!error)
		error = resolve(AT(word, block, 36), AT(unsigned char *, block, 28), to);
	if (!error)
	{
		strcat(to, strrchr(from, '/'));
		error = access(to, F_OK) == 0 ? dupFNErr : rename(from, to) ? -36 : 0;
	}
	return block_result(block, error);
}

/* ---------- threads */

struct thread
{
	ucontext_t context;
	word entry, parameter;
	word *result, identifier;
	int finished;
	struct thread *next;
};

static struct thread main_thread, *current = &main_thread;
static word thread_count = 1;

static void *stack_new(word size)
{
	char *stack = mmap(NULL, size + 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	mprotect(stack, 0x1000, PROT_NONE);
	return stack + 0x1000;
}

static void yield(void)
{
	struct thread *from = current, *to = current->next;

	while (to->finished)
		to = to->next;
	if (to == from)
		return;
	current = to;
	swapcontext(&from->context, &to->context);
}

static void thread_start(void)
{
	word arguments[8] = { current->parameter };
	word result = mac_invoke((const word *)current->entry, arguments);

	if (current->result)
		*current->result = result;
	current->finished = 1;
	yield();
}

static void context_make(ucontext_t *context, word size, void (*start)(void))
{
	getcontext(context);
	context->uc_stack.ss_sp = stack_new(size);
	context->uc_stack.ss_size = size;
	context->uc_link = NULL;
	makecontext(context, start, 0);
}

static void thread_new(word entry, word parameter, word size, word *result, word *identifier)
{
	struct thread *thread = calloc(1, sizeof(*thread));

	thread->entry = entry;
	thread->parameter = parameter;
	thread->result = result;
	thread->identifier = ++thread_count;
	context_make(&thread->context, size ? size : 0x10000, thread_start);
	thread->next = current->next;
	current->next = thread;
	if (identifier)
		*identifier = thread->identifier;
	if (heap_used + size > heap_size)
		fprintf(stderr, "mac_run: no room for a thread's stack\n");
	heap_used += size;
}

/* ---------- sound: buffers take the time they play for */

static struct channel
{
	word record[64];
	word callback;
	uint64_t free_at;
	struct
	{
		short command[4];
		uint64_t time;
	} queue[64];
	int first, count;
	unsigned long buffers, peak;
} channel;

static void sound_run(void)
{
	uint64_t now = microseconds();

	while (channel.count && channel.queue[channel.first].time <= now)
	{
		word arguments[8] = { (word)channel.record, (word)channel.queue[channel.first].command };

		if (channel.callback)
			mac_invoke((const word *)channel.callback, arguments);
		channel.first = (channel.first + 1) % 64;
		channel.count--;
	}
}

static int sound_command(const unsigned char *command)
{
	short number = AT(short, command, 0);

	if (number == 81) /* bufferCmd */
	{
		const unsigned char *header = AT(const unsigned char *, command, 4);
		word frames = AT(word, header, 22), rate = AT(word, header, 8) >> 16;
		const short *samples = AT(const short *, header, 0);
		uint64_t now = microseconds();
		word index;

		if (header[20] != 0xFF || AT(word, header, 4) != 2 || AT(short, header, 48) != 16)
			die("a sound header that is not 16-bit stereo's: encode %d, %u channels, %d bits", header[20],
				AT(word, header, 4), AT(short, header, 48));
		if (channel.free_at < now)
			channel.free_at = now;
		channel.free_at += (uint64_t)frames * 1000000 / (rate ? rate : 44100);
		channel.buffers++;
		for (index = 0; index < frames * 2; index++)
			if ((unsigned long)abs(samples[index]) > channel.peak)
				channel.peak = (unsigned long)abs(samples[index]);
	}
	else if (number == 13 && channel.count < 64) /* callBackCmd */
	{
		int at = (channel.first + channel.count++) % 64;

		memcpy(channel.queue[at].command, command, 8);
		channel.queue[at].time = channel.free_at;
	}
	return 0;
}

/* ---------- windows, the mouse and the keyboard */

enum
{
	SCREEN_W = 1024, SCREEN_H = 768,
};

static short device_record[31], pixels_record[25];
static void *device_pointer = device_record, *pixels_pointer = pixels_record;
static short window_place[4];
static unsigned char window_record[256];
static int window_shown;

static void keys_get(unsigned char *keys)
{
	const char *script = getenv("MAC_RUN_KEYS");
	unsigned long now = (unsigned long)((microseconds() - 60000000) / 1000);

	memset(keys, 0, 16);
	while (script && *script)
	{
		unsigned long at = strtoul(script, (char **)&script, 10), code;

		if (*script == ':')
			script++;
		code = strtoul(script, (char **)&script, 10) & 127;
		if (now >= at && now < at + 400)
			keys[code >> 3] |= 1 << (code & 7);
		if (*script == ',')
			script++;
		else
			break;
	}
}

static void **region_new(void)
{
	void **region = handle_new(10, 0);

	memset(*region, 0, 10);
	AT(short, *region, 0) = 10;
	return region;
}

/* ---------- the functions */

static const char **import_names;
static int import_count;
static word (*vectors)[2];

static const char *agl_names[] =
{
	"aglChoosePixelFormat", "aglDestroyPixelFormat", "aglDescribePixelFormat", "aglCreateContext", "aglDestroyContext", "aglSetDrawable",
	"aglUpdateContext", "aglSetCurrentContext", "aglSwapBuffers", "aglSetInteger", "aglGetError",
	"aglQueryRendererInfo", "aglDestroyRendererInfo", "aglNextRendererInfo", "aglDescribeRenderer",
};

static const struct
{
	const char *name, *parameters;
	void *function;
} gl_functions[] =
{
#define ENTRY(type, name, parameters) { #name, #parameters, (void *)name##_ },
	RETRO_GL_FUNCTIONS(ENTRY)
	RETRO_GL_MULTITEXTURE_FUNCTIONS(ENTRY)
#undef ENTRY
};

enum
{
	AGL_COUNT = sizeof(agl_names) / sizeof(*agl_names),
	GL_COUNT = sizeof(gl_functions) / sizeof(*gl_functions),
	AGL_FIRST = 1000,
	GL_FIRST = 2000,
};

/* (a float takes a register for whole numbers too on the Mac, a double two:
not on Linux) */
static word gl_call(int index, struct call *call)
{
	const char *parameter = gl_functions[index].parameters + 1;
	word whole[12] = { 0 };
	double real[8] = { 0 };
	int slot = 0, wholes = 0, reals = 0;

	while (*parameter && *parameter != ')' && strncmp(parameter, "void)", 5))
	{
		size_t length = strcspn(parameter, ",)");
		int pointer = memchr(parameter, '*', length) != NULL;

		if (!pointer && (!strncmp(parameter, "RGLfloat", 8) || !strncmp(parameter, "RGLdouble", 9)))
		{
			real[reals] = call->f[reals];
			reals++;
			slot += !strncmp(parameter, "RGLdouble", 9) ? 2 : 1;
		}
		else
			whole[wholes++] = argument(call, slot++);
		parameter += length;
		while (*parameter == ',' || *parameter == ' ')
			parameter++;
	}
	return ((word (*)(word, word, word, word, word, word, word, word, word, word, word, word, double, double, double,
		double, double, double, double, double))gl_functions[index].function)(whole[0], whole[1], whole[2], whole[3],
		whole[4], whole[5], whole[6], whole[7], whole[8], whole[9], whole[10], whole[11], real[0], real[1], real[2],
		real[3], real[4], real[5], real[6], real[7]);
}

static word agl_call(const char *name, struct call *call)
{
	static int swaps;

	if (!strcmp(name, "aglSwapBuffers"))
	{
		if (++swaps == 1 || swaps % 100 == 0)
			fprintf(stderr, "mac_run: %d frames at %.1f s; heap %lu KB (at most %lu of %lu), temporary %lu KB; "
				"%lu sound buffers, loudest %lu\n", swaps, (microseconds() - 60000000) / 1e6, heap_used >> 10,
				heap_peak >> 10, heap_size >> 10, temporary_used >> 10, channel.buffers, channel.peak);
		frame_end();
	}
	else if (!strcmp(name, "aglCreateContext"))
		record_begin();
	else if (!strcmp(name, "aglSetDrawable") && call->r[1] != (word)window_record)
		die("OpenGL is given something that is not the window");
	else if (!strcmp(name, "aglDescribePixelFormat"))
		*(word *)call->r[2] = call->r[1] == 12 ? 24 : 8;
	else if (!strcmp(name, "aglGetError") || !strcmp(name, "aglQueryRendererInfo") || !strcmp(name, "aglNextRendererInfo"))
		return 0;
	return 1;
}

static void text_print(const char *what, const unsigned char *text)
{
	if (text)
		fprintf(stderr, "mac_run: %s: %.*s\n", what, text[0], text + 1);
}

/* the program's end */
static void finish(const char *how)
{
	fprintf(stderr, "mac_run: %s after %.1f s and %ld frames\n", how, (microseconds() - 60000000) / 1e6, frame);
	flush();
	fflush(NULL);
	_exit(0);
}

word mac_call(word number, struct call *call)
{
	const char *name;
	word *r = call->r;
	char path[1024];
	int error;

#define IS(text) (!strcmp(name, text))
	if (number >= GL_FIRST)
		return gl_call((int)number - GL_FIRST, call);
	if (number >= AGL_FIRST)
		return agl_call(agl_names[number - AGL_FIRST], call);
	name = import_names[number];
	if (getenv("MAC_RUN_TRACE") && strcmp(name, "Microseconds") && strcmp(name, "YieldToAnyThread"))
		fprintf(stderr, "%s %x %x %x %x\n", name, r[0], r[1], r[2], r[3]);

	/* time and threads */
	if (IS("Microseconds"))
	{
		*(uint64_t *)r[0] = microseconds();
		return 0;
	}
	if (IS("YieldToAnyThread"))
	{
		static uint64_t slept;

		sound_run();
		yield();
		/* (a program that only waits need not take the whole machine) */
		if (microseconds() - slept > 20000)
		{
			usleep(100);
			slept = microseconds();
		}
		return 0;
	}
	if (IS("NewThread"))
	{
		thread_new(r[1], r[2], r[3], (word *)r[5], (word *)r[6]);
		return 0;
	}

	/* memory */
	if (IS("NewPtr") || IS("NewPtrClear"))
	{
		void *pointer = block_new(r[0], 0);

		if (pointer && IS("NewPtrClear"))
			memset(pointer, 0, r[0]);
		LOW(short, 0x0220) = pointer ? 0 : -108;
		return (word)pointer;
	}
	if (IS("DisposePtr"))
		return block_free((void *)r[0]), 0;
	if (IS("GetPtrSize"))
		return ((struct block *)r[0])[-1].size;
	if (IS("SetPtrSize"))
	{
		/* (a block that cannot move seldom grows) */
		struct block *block = (struct block *)r[0] - 1;

		LOW(short, 0x0220) = r[1] <= block->size ? 0 : -108;
		return 0;
	}
	if (IS("NewHandle"))
		return (word)handle_new(r[0], 0);
	if (IS("TempNewHandle"))
	{
		void **handle = handle_new(r[0], 1);

		*(short *)r[1] = handle ? 0 : -108;
		return (word)handle;
	}
	if (IS("DisposeHandle"))
		return block_free(*(void **)r[0]), block_free((void *)r[0]), 0;
	if (IS("FreeMem"))
		return heap_size - heap_used;
	if (IS("TempFreeMem"))
		return (120U << 20) - temporary_used;

	/* files */
	if (IS("HCreate"))
	{
		error = resolve(r[1], (unsigned char *)r[2], path);
		if (error == fnfErr)
		{
			int descriptor = open(path, O_CREAT | O_EXCL | O_RDWR, 0644);

			close(descriptor);
			return descriptor < 0 ? -36 : 0;
		}
		return error ? error : dupFNErr;
	}
	if (IS("HOpenDF"))
		return file_open(r[1], (unsigned char *)r[2], (signed char)r[3], (short *)r[4]);
	if (IS("FSClose"))
	{
		if (file_of(r[0]) < 0)
			return rfNumErr;
		close(file_of(r[0]));
		free(files[r[0]].path);
		files[r[0]].path = NULL;
		return 0;
	}
	if (IS("FSRead") || IS("FSWrite"))
	{
		int descriptor = file_of(r[0]), writing = IS("FSWrite");
		word count = *(word *)r[1];
		long done;

		if (descriptor < 0)
			return rfNumErr;
		if (writing && !files[r[0]].writes)
			return wrPermErr;
		if ((int)count < 0)
			return paramErr;
		done = writing ? write(descriptor, (void *)r[2], count) : read(descriptor, (void *)r[2], count);
		if (done < 0)
			return -36;
		*(word *)r[1] = (word)done;
		return (word)done < count ? writing ? -34 : eofErr : 0;
	}
	if (IS("GetFPos") || IS("GetEOF") || IS("SetFPos") || IS("SetEOF"))
	{
		int descriptor = file_of(r[0]);
		struct stat information;
		long position;

		if (descriptor < 0)
			return rfNumErr;
		fstat(descriptor, &information);
		position = lseek(descriptor, 0, SEEK_CUR);
		if (IS("GetFPos"))
			*(word *)r[1] = (word)position;
		else if (IS("GetEOF"))
			*(word *)r[1] = (word)information.st_size;
		else if (IS("SetEOF"))
		{
			if (!files[r[0]].writes)
				return wrPermErr;
			if (ftruncate(descriptor, (long)r[1]) != 0)
				return -34;
			if (position > (long)r[1])
				lseek(descriptor, (long)r[1], SEEK_SET);
		}
		else
		{
			long to = (long)r[2] + ((short)r[1] == 1 ? 0 : (short)r[1] == 2 ? (long)information.st_size : position);

			if (to < 0)
				return posErr;
			lseek(descriptor, to > information.st_size ? (long)information.st_size : to, SEEK_SET);
			return to > information.st_size ? eofErr : 0;
		}
		return 0;
	}
	if (IS("HDelete"))
	{
		error = resolve(r[1], (unsigned char *)r[2], path);
		return error ? error : file_in_use(path, 0) ? fBsyErr : remove(path) ? fBsyErr : 0;
	}
	if (IS("HRename"))
	{
		char to[1024];
		const unsigned char *wanted = (unsigned char *)r[3];

		error = resolve(r[1], (unsigned char *)r[2], path);
		if (error)
			return error;
		if (wanted[0] > 31)
			return bdNamErr;
		strcpy(to, path);
		sprintf(strrchr(to, '/') + 1, "%.*s", wanted[0], wanted + 1);
		return access(to, F_OK) == 0 && strcasecmp(to, path) ? dupFNErr : rename(path, to) ? -36 : 0;
	}
	if (IS("DirCreate"))
	{
		error = resolve(r[1], (unsigned char *)r[2], path);
		if (error != fnfErr)
			return error ? error : dupFNErr;
		if (mkdir(path, 0755) != 0)
			return -36;
		*(word *)r[3] = folder_number(path);
		return 0;
	}
	if (IS("HSetFLock") || IS("HRstFLock"))
	{
		error = resolve(r[1], (unsigned char *)r[2], path);
		return error ? error : chmod(path, IS("HSetFLock") ? 0444 : 0644) ? -36 : 0;
	}
	if (IS("PBGetCatInfoSync"))
		return catalogue_get((void *)r[0]);
	if (IS("PBSetCatInfoSync"))
		return catalogue_set((void *)r[0]);
	if (IS("PBCatMoveSync"))
		return catalogue_move((void *)r[0]);
	if (IS("PBFlushFileSync"))
		return block_result((void *)r[0], 0);
	if (IS("PBHGetVInfoSync"))
	{
		AT(unsigned short, r[0], 46) = 60000;
		AT(word, r[0], 48) = 0x20000;
		AT(unsigned short, r[0], 62) = 30000;
		return block_result((void *)r[0], 0);
	}
	if (IS("FSMakeFSSpec"))
	{
		memset((void *)r[3], 0, 70);
		*(short *)r[3] = -1;
		return resolve(r[1], (unsigned char *)r[2], path);
	}

	/* the system */
	if (IS("Gestalt"))
	{
		if (r[0] != 0x72616D20) /* 'ram ' */
			return -5551;
		*(word *)r[1] = 256U << 20;
		return 0;
	}
	if (IS("ExitToShell"))
		finish("ended");
	if (IS("ReadLocation"))
		return memset((void *)r[0], 0, 12), AT(word, r[0], 8) = 0x00FFB9B0, 0;
	if (IS("GetSharedLibrary"))
	{
		*(word *)r[3] = 1;
		text_print("library", (unsigned char *)r[0]);
		/* (no DrawSprocket: the screen has its one mode) */
		if (memcmp((unsigned char *)r[0] + 1, "OpenGL", 6))
			return -2804;
		return getenv("MAC_RUN_NO_OPENGL") ? -2804 : 0;
	}
	if (IS("FindSymbol"))
	{
		const unsigned char *wanted = (unsigned char *)r[1];
		int index;

		for (index = 0; index < AGL_COUNT + GL_COUNT; index++)
		{
			const char *known = index < AGL_COUNT ? agl_names[index] : gl_functions[index - AGL_COUNT].name;

			if (strlen(known) == wanted[0] && !memcmp(known, wanted + 1, wanted[0]))
			{
				word (*vector)[2] = vectors + import_count + index;

				(*vector)[1] = index < AGL_COUNT ? AGL_FIRST + index : GL_FIRST + index - AGL_COUNT;
				*(word *)r[2] = (word)vector;
				return 0;
			}
		}
		text_print("no symbol", wanted);
		return -2802;
	}
	/* a message: its texts are the items of a list, and its first button is
	pressed */
	if (IS("NewDialog"))
	{
		unsigned char *item = **(unsigned char ***)&r[8];
		int count = *(short *)item + 1;

		for (item += 2; count--; item += 14 + ((item[13] + 1) & ~1))
			text_print("alert", item + 13);
		return (word)window_record;
	}
	if (IS("ModalDialog"))
		return *(short *)r[1] = 1, 0;
	if (IS("TickCount"))
		return (word)(microseconds() * 6 / 100000);

	if (IS("NewRoutineDescriptor"))
		return r[0];

	/* sound */
	if (IS("SndNewChannel"))
	{
		*(word *)r[0] = (word)channel.record;
		channel.callback = r[3];
		return 0;
	}
	if (IS("SndDoCommand"))
		return sound_command((unsigned char *)r[1]);
	if (IS("SndDisposeChannel"))
		return channel.count = 0;

	/* windows and events */
	if (IS("HasDepth"))
		return 1;
	if (IS("SetDepth"))
		return AT(short, pixels_record, 32) = (short)r[1], 0;
	if (IS("GetMainDevice"))
		return (word)&device_pointer;
	if (IS("NewCWindow"))
	{
		memcpy(window_place, (void *)r[1], 8);
		window_shown = 1;
		fprintf(stderr, "mac_run: a window at %d %d, %d x %d\n", window_place[1], window_place[0],
			window_place[3] - window_place[1], window_place[2] - window_place[0]);
		text_print("its title", (unsigned char *)r[2]);
		return (word)window_record;
	}
	if (IS("GetGrayRgn"))
		return LOW(word, 0x09EE);
	if (IS("NewRgn"))
		return (word)region_new();
	if (IS("DisposeRgn"))
		return block_free(*(void **)r[0]), block_free((void *)r[0]), 0;
	if (IS("SetRect"))
	{
		short *rectangle = (short *)r[0];

		rectangle[1] = (short)r[1];
		rectangle[0] = (short)r[2];
		rectangle[3] = (short)r[3];
		rectangle[2] = (short)r[4];
		return 0;
	}
	if (IS("GetMouse"))
	{
		short *place = (short *)r[0];

		place[0] = LOW(short, 0x0828) - window_place[0];
		place[1] = LOW(short, 0x082A) - window_place[1];
		return 0;
	}
	if (IS("LocalToGlobal") || IS("GlobalToLocal"))
	{
		short *place = (short *)r[0], sign = IS("LocalToGlobal") ? 1 : -1;

		place[0] += sign * window_place[0];
		place[1] += sign * window_place[1];
		return 0;
	}
	if (IS("GetKeys"))
		return keys_get((unsigned char *)r[0]), 0;
	if (IS("WaitNextEvent"))
	{
		sound_run();
		memset((void *)r[1], 0, 16);
		return 0;
	}
	if (IS("FrontWindow"))
		return (word)window_record;
	if (IS("GetScrap"))
		return -102;
	{
		/* (what draws, or needs nothing done) */
		static const char quiet[] = " MoreMasters TEInit InitFonts InitCursor InitGraf InitDialogs InitWindows InitMenus "
			"MaxApplZone FlushEvents ShowCursor HideCursor SelectWindow EndUpdate BeginUpdate ZeroScrap EraseRect "
			"GetVRefNum FlushVol DrawDialog DisposeDialog GetPort PenSize PenNormal FrameRoundRect SysBeep HUnlock SetHandleSize "
			"DiffRgn UnionRgn SetRectRgn RGBBackColor SizeWindow SetPort DrawMenuBar HLockHi DisposeWindow PutScrap ";
		char wanted[64];

		snprintf(wanted, sizeof(wanted), " %s ", name);
		if (!strstr(quiet, wanted))
			die("no %s here", name);
	}
	return 0;
}

/* ---------- the code fragment */

static word section_address[4], code_size, data_size;

static void relocate(const unsigned char *chunk, word chunks, word section)
{
	word address = section_address[section], section_c = section_address[0], section_d = section_address[1];
	word import = 0, at = 0;
	static struct { word at, left; } repeat[1];

	repeat[0].left = 0;
#define CHUNK(index) (word)(chunk[(index) * 2] << 8 | chunk[(index) * 2 + 1])
#define ADD(value) (*(word *)address += (value), address += 4)
	while (at < chunks)
	{
		word code = CHUNK(at), count, index;

		if (code >> 14 == 0)
		{
			address += (code >> 6 & 0xFF) * 4;
			for (count = code & 0x3F; count; count--)
				ADD(section_d);
		}
		else if (code >> 13 == 2)
		{
			for (count = (code & 0x1FF) + 1; count; count--)
			{
				switch (code >> 9 & 15)
				{
				case 0: ADD(section_c); break;
				case 1: ADD(section_d); break;
				case 2: ADD(section_c); ADD(section_d); address += 4; break;
				case 3: ADD(section_c); ADD(section_d); break;
				case 4: ADD(section_d); address += 4; break;
				case 5: ADD((word)vectors[import]); import++; break;
				default: die("relocation %04x", code);
				}
			}
		}
		else if (code >> 13 == 3)
		{
			index = code & 0x1FF;
			switch (code >> 9 & 15)
			{
			case 0: ADD((word)vectors[index]); import = index + 1; break;
			case 1: section_c = section_address[index]; break;
			case 2: section_d = section_address[index]; break;
			case 3: ADD(section_address[index]); break;
			default: die("relocation %04x", code);
			}
		}
		else if (code >> 12 == 8)
			address += (code & 0xFFF) + 1;
		else if (code >> 12 == 9 || code >> 10 == 0x2C)
		{
			int large = code >> 10 == 0x2C;
			word back = large ? (code >> 6 & 15) + 1 : (code >> 8 & 15) + 1;

			if (repeat[0].left == 0 || repeat[0].at != at)
			{
				repeat[0].at = at;
				repeat[0].left = (large ? (code & 0x3F) << 16 | CHUNK(at + 1) : (code & 0xFF) + 1) + 1;
			}
			if (--repeat[0].left)
			{
				at -= back;
				continue;
			}
			at += large;
		}
		else if (code >> 10 == 0x28)
		{
			address = section_address[section] + ((code & 0x3FF) << 16 | CHUNK(at + 1));
			at++;
		}
		else if (code >> 10 == 0x29)
		{
			index = (code & 0x3FF) << 16 | CHUNK(at + 1);
			at++;
			ADD((word)vectors[index]);
			import = index + 1;
		}
		else if (code >> 10 == 0x2D)
		{
			index = (code & 0x3F) << 16 | CHUNK(at + 1);
			at++;
			switch (code >> 6 & 15)
			{
			case 0: ADD(section_address[index]); break;
			case 1: section_c = section_address[index]; break;
			case 2: section_d = section_address[index]; break;
			default: die("relocation %04x", code);
			}
		}
		else
			die("relocation %04x", code);
		at++;
	}
}

static const word *fragment_load(const char *name)
{
	int descriptor = open(name, O_RDONLY), sections, index;
	struct stat information;
	const unsigned char *file, *loader = NULL;
	const word *header;
	const char *strings;

	if (descriptor < 0 || fstat(descriptor, &information))
		die("no %s", name);
	file = mmap(NULL, information.st_size, PROT_READ, MAP_PRIVATE, descriptor, 0);
	if (memcmp(file, "Joy!peffpwpc", 12))
		die("%s is not a PowerPC code fragment", name);
	sections = AT(unsigned short, file, 32);
	for (index = 0; index < sections && index < 4; index++)
	{
		const word *section = (const word *)(file + 40 + 28 * index);
		int kind = file[40 + 28 * index + 24];

		if (kind == 4)
			loader = file + section[5];
		else if (kind == 0 || kind == 1)
		{
			char *memory = mmap(NULL, section[2] + 0x2000, PROT_READ | PROT_WRITE | (kind == 0 ? PROT_EXEC : 0),
				MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

			memcpy(memory, file + section[5], section[4]);
			if (kind == 0)
			{
				__builtin___clear_cache(memory, memory + section[4]);
				/* (the code is shared, and not to be written) */
				mprotect(memory, (section[2] + 0xFFF) & ~0xFFFU, PROT_READ | PROT_EXEC);
				code_size = section[2];
			}
			else
				data_size += section[2];
			section_address[index] = (word)memory;
		}
		else
			die("a section of kind %d", kind);
	}
	header = (const word *)loader;
	import_count = (int)header[7];
	strings = (const char *)loader + header[10];
	import_names = calloc(import_count, sizeof(*import_names));
	vectors = calloc(import_count + AGL_COUNT + GL_COUNT, sizeof(*vectors));
	for (index = 0; index < import_count + AGL_COUNT + GL_COUNT; index++)
	{
		vectors[index][0] = (word)mac_entry;
		vectors[index][1] = (word)index;
	}
	for (index = 0; index < import_count; index++)
		import_names[index] = strings + (((const word *)(loader + 56 + 24 * header[6]))[index] & 0xFFFFFF);
	for (index = 0; index < (int)header[8]; index++)
	{
		const unsigned char *relocation = loader + 56 + 24 * header[6] + 4 * import_count + 12 * index;

		relocate(loader + header[9] + AT(word, relocation, 8), AT(word, relocation, 4), AT(unsigned short, relocation, 0));
	}
	if (header[2] != 0xFFFFFFFF)
		die("an initialization routine");
	return (const word *)(section_address[header[0]] + header[1]);
}

/* ---------- a fault: where, for mac_run.py to name */

void fault_entry(int signal, siginfo_t *information, void *context);
/* (r2 is the Mac's when its code faults, and Linux's C library needs its own) */
__asm__(
"	.globl fault_entry\n"
"fault_entry:\n"
"	lis	12, host_r2@ha\n	lwz	2, host_r2@l(12)\n"
"	lis	12, host_r13@ha\n	lwz	13, host_r13@l(12)\n"
"	b	faulted\n");

void faulted(int signal, siginfo_t *information, void *context)
{
	const ucontext_t *place = context;
	const word *registers = (const word *)place->uc_mcontext.uc_regs->gregs;
	word stack = (word)registers[1];
	int depth;

	(void)information;
	fprintf(stderr, "mac_run: signal %d at address %08lx, code %x, from %x\n", signal, (unsigned long)registers[41],
		(word)registers[32] - section_address[0], (word)registers[36] - section_address[0]);
	for (depth = 0; depth < 32; depth++)
		fprintf(stderr, "r%d %08lx%c", depth, (unsigned long)registers[depth], depth % 8 == 7 ? '\n' : ' ');
	for (depth = 0; depth < 24 && stack > 0x10000 && !(stack & 3); depth++)
	{
		stack = *(word *)stack;
		if (stack > 0x10000)
			fprintf(stderr, "mac_run: frame %x\n", ((word *)stack)[2] - section_address[0]);
	}
	flush();
	_exit(4);
}

static const word *program_entry;

static void program_start(void)
{
	word arguments[8] = { 0 };

	mac_invoke(program_entry, arguments);
	finish("returned");
}

int main(int count, char **arguments)
{
	static char alternate[0x10000];
	stack_t stack = { .ss_sp = alternate, .ss_size = sizeof(alternate) };
	struct sigaction action;
	char folder[4096];

	if (count != 3)
		return fprintf(stderr, "usage: mac_run Halo.pef folder\n"), 2;
	if (mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != NULL)
		die("no page at address 0 (qemu-ppc -B 0x100000000)");
	/* (nothing useful is at 0 on a Mac either, but it can be read) */
	memset(NULL, 0x5A, 0x4000);
	setvbuf(stderr, NULL, _IOLBF, 0);
	__asm__("stw 2, %0\n\tstw 13, %1" : "=m"(host_r2), "=m"(host_r13));
	realpath(arguments[2], folder);
	folder_number(folder);
	program_entry = fragment_load(arguments[1]);
	/* (without virtual memory the program's code is in its partition) */
	heap_size = PARTITION - MAIN_STACK - code_size - data_size;
	LOW(short, 0x0BAA) = 20;
	LOW(word, 0x0828) = LOW(word, 0x082C) = LOW(word, 0x0830) = 300 << 16 | 400;
	LOW(word, 0x09EE) = (word)region_new();
	microseconds();
	AT(void *, device_record, 22) = &pixels_pointer;
	AT(short, device_record, 38) = SCREEN_H;
	AT(short, device_record, 40) = SCREEN_W;
	AT(short, pixels_record, 10) = SCREEN_H;
	AT(short, pixels_record, 12) = SCREEN_W;
	AT(short, pixels_record, 32) = 32;
	fprintf(stderr, "mac_run: %u KB of code, %u KB of data, %lu KB left for the heap\n", code_size >> 10, data_size >> 10,
		heap_size >> 10);
	sigaltstack(&stack, NULL);
	memset(&action, 0, sizeof(action));
	action.sa_sigaction = fault_entry;
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigaction(SIGSEGV, &action, NULL);
	sigaction(SIGBUS, &action, NULL);
	sigaction(SIGILL, &action, NULL);
	sigaction(SIGFPE, &action, NULL);
	sigaction(SIGTRAP, &action, NULL);
	main_thread.next = &main_thread;
	context_make(&main_thread.context, MAIN_STACK, program_start);
	setcontext(&main_thread.context);
	return 1;
}
