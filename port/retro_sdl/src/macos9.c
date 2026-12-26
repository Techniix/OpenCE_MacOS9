/*
MACOS9.C

The Mac OS 9 backend of the SDL-compatible layer (port/retro_sdl/README.md):
the SDL 3 functions OpenCE's platform layer calls that depend on the system,
on the Toolbox that Mac OS 8.6 and 9 have. OpenGL is Apple's, through AGL,
looked up as the program runs; sound is the Sound Manager's; threads are
port/macos9/src/threads.c's.

Gamepads are in macos9_pads.c. What it does without: recording, the 2D renderer
(the updater's window), PNG pictures, colour pointers, display modes other
than the desktop's (fullscreen covers the screen as it is).
*/

#include <Multiverse.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#include "retro_sdl_backend.h"
#include "posix.h"
#include "../../macos9/src/application.h"

/* macos9_pads.c */
void macos9_pads_pump(void);

int coop_nanosleep(const struct timespec *duration, struct timespec *remaining);
void platform_log(const char *format, ...);

/* ---------- start-up and time */

/* what the toolchain's own headers leave out (InterfaceLib has it) */
struct wide_count
{
	unsigned long high, low;
};
extern pascal void Microseconds(struct wide_count *count);

enum
{
	suspendResumeMessage = 1,
	resumeFlag = 1,
};

static Uint64 microseconds(void)
{
	struct wide_count count;

	Microseconds(&count);
	return (Uint64)count.high << 32 | count.low;
}

static Uint64 start_time;

bool SDL_Init(SDL_InitFlags flags)
{
	(void)flags;
	SDL_GetTicksNS();
	return true;
}

Uint64 SDL_GetTicksNS(void)
{
	Uint64 now = microseconds();

	if (!start_time)
		start_time = now;
	return (now - start_time) * 1000;
}

Uint64 SDL_GetTicks(void)
{
	return SDL_GetTicksNS() / 1000000;
}

void SDL_DelayPrecise(Uint64 nanoseconds)
{
	struct timespec duration;

	duration.tv_sec = (time_t)(nanoseconds / 1000000000ULL);
	duration.tv_nsec = (long)(nanoseconds % 1000000000ULL);
	coop_nanosleep(&duration, NULL);
}

void SDL_Delay(Uint32 milliseconds)
{
	SDL_DelayPrecise((Uint64)milliseconds * 1000000);
}

bool SDL_GetCurrentTime(SDL_Time *ticks)
{
	struct timespec now;

	clock_gettime(CLOCK_REALTIME, &now);
	*ticks = (SDL_Time)now.tv_sec * 1000000000LL + now.tv_nsec;
	return true;
}

/* ---------- threads and locks */

struct SDL_Thread
{
	pthread_t thread;
	SDL_ThreadFunction function;
	void *data;
	int status;
};

struct SDL_Mutex
{
	pthread_mutex_t mutex;
};

struct SDL_Condition
{
	pthread_cond_t condition;
};

static void *thread_main(void *argument)
{
	SDL_Thread *thread = argument;

	thread->status = thread->function(thread->data);
	return NULL;
}

SDL_Thread *SDL_CreateThreadRuntime(SDL_ThreadFunction function, const char *name, void *data,
	SDL_FunctionPointer begin, SDL_FunctionPointer end)
{
	SDL_Thread *thread = calloc(1, sizeof(*thread));

	(void)name;
	(void)begin;
	(void)end;
	if (thread)
	{
		thread->function = function;
		thread->data = data;
		if (pthread_create(&thread->thread, NULL, thread_main, thread) == 0)
			return thread;
		free(thread);
	}
	SDL_SetError("cannot start a thread");
	return NULL;
}

void SDL_WaitThread(SDL_Thread *thread, int *status)
{
	if (!thread)
		return;
	pthread_join(thread->thread, NULL);
	if (status)
		*status = thread->status;
	free(thread);
}

/* (its few bytes are kept: it may still run) */
void SDL_DetachThread(SDL_Thread *thread)
{
	if (thread)
		pthread_detach(thread->thread);
}

SDL_ThreadID SDL_GetCurrentThreadID(void)
{
	return (SDL_ThreadID)(unsigned long)pthread_self();
}

SDL_Mutex *SDL_CreateMutex(void)
{
	SDL_Mutex *mutex = calloc(1, sizeof(*mutex));

	if (mutex)
		mutex->mutex.recursive = 1;
	return mutex;
}

void SDL_DestroyMutex(SDL_Mutex *mutex)
{
	free(mutex);
}

void SDL_LockMutex(SDL_Mutex *mutex)
{
	if (mutex)
		pthread_mutex_lock(&mutex->mutex);
}

void SDL_UnlockMutex(SDL_Mutex *mutex)
{
	if (mutex)
		pthread_mutex_unlock(&mutex->mutex);
}

SDL_Condition *SDL_CreateCondition(void)
{
	return calloc(1, sizeof(SDL_Condition));
}

void SDL_SignalCondition(SDL_Condition *condition)
{
	pthread_cond_signal(&condition->condition);
}

void SDL_BroadcastCondition(SDL_Condition *condition)
{
	pthread_cond_broadcast(&condition->condition);
}

bool SDL_WaitConditionTimeout(SDL_Condition *condition, SDL_Mutex *mutex, Sint32 milliseconds)
{
	struct timespec deadline;

	if (milliseconds < 0)
		return pthread_cond_wait(&condition->condition, &mutex->mutex) == 0;
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_sec += milliseconds / 1000;
	deadline.tv_nsec += (milliseconds % 1000) * 1000000L;
	if (deadline.tv_nsec >= 1000000000L)
	{
		deadline.tv_nsec -= 1000000000L;
		deadline.tv_sec++;
	}
	return pthread_cond_timedwait(&condition->condition, &mutex->mutex, &deadline) == 0;
}

/* ---------- files (port/macos9/src/files.c) */

const char *SDL_GetBasePath(void)
{
	return "./";
}

bool SDL_GetPathInfo(const char *path, SDL_PathInfo *information)
{
	struct posix_file_information file;

	if (information)
		memset(information, 0, sizeof(*information));
	if (posix_stat(path, &file) != 0)
		return SDL_SetError("no file %s", path);
	if (information)
	{
		information->type = file.flags & _posix_file_is_directory ? SDL_PATHTYPE_DIRECTORY : SDL_PATHTYPE_FILE;
		information->size = file.size_low;
		information->modify_time = (SDL_Time)file.modification_seconds * 1000000000LL;
		information->create_time = (SDL_Time)file.creation_seconds * 1000000000LL;
		information->access_time = information->modify_time;
	}
	return true;
}

/* (and the folders it is in, as SDL's) */
bool SDL_CreateDirectory(const char *path)
{
	char folder[256];
	size_t length = strlen(path), index;

	if (length >= sizeof(folder))
		return SDL_SetError("path too long");
	for (index = 1; index <= length; index++)
	{
		struct posix_file_information file;

		if (path[index] != '/' && path[index] != '\0')
			continue;
		memcpy(folder, path, index);
		folder[index] = '\0';
		if (posix_stat(folder, &file) != 0 && posix_make_directory(folder) != 0)
			return SDL_SetError("cannot make the folder %s", folder);
	}
	return true;
}

bool SDL_RemovePath(const char *path)
{
	return remove(path) == 0 ? true : SDL_SetError("cannot remove %s", path);
}

bool SDL_RenamePath(const char *old_path, const char *new_path)
{
	return rename(old_path, new_path) == 0 ? true : SDL_SetError("cannot rename %s", old_path);
}

bool retro_sdl_list_directory(const char *path, void (*add)(void *context, const char *name), void *context)
{
	void *directory = posix_directory_open(path);
	char name[64];

	if (!directory)
		return SDL_SetError("cannot read %s", path);
	while (posix_directory_next(directory, name, sizeof(name)))
		add(context, name);
	posix_directory_close(directory);
	return true;
}

/* ---------- the display */

/* DrawSprocket, which every Mac OS 9 has: the screen's modes, and the game's
among them while it runs. Without it (or on a screen of one mode) the screen
stays as it is. The toolchain has the library but not its header. */

struct dsp_attributes
{
	long frequency;
	unsigned long width, height;
	unsigned long reserved[2];
	/* 0 any, 1 if possible, 2 needed */
	unsigned long color_needs;
	void *color_table;
	unsigned long options;
	/* a bit for each number of bits a pixel (16, 32) */
	unsigned long back_buffer_depths, display_depths;
	unsigned long back_buffer_best, display_best;
	unsigned long pages;
	char filler[3];
	unsigned char must_confirm;
	unsigned long reserved_too[4];
};

typedef struct dsp_context_record *dsp_context;

enum
{
	DSP_ACTIVE = 0,
	DSP_PAUSED = 1,
	DSP_INACTIVE = 2,
	DSP_COLOR_NEEDED = 2,
	DSP_CONFIRM_SWITCH = -30448,
	MAXIMUM_DISPLAY_MODES = 24,
};

#define DSP_FUNCTIONS(X) \
	X(DSpStartup, (void)) \
	X(DSpShutdown, (void)) \
	X(DSpGetFirstContext, (unsigned long display, dsp_context *context)) \
	X(DSpGetNextContext, (dsp_context current, dsp_context *context)) \
	X(DSpContext_GetAttributes, (dsp_context context, struct dsp_attributes *attributes)) \
	X(DSpContext_Reserve, (dsp_context context, struct dsp_attributes *attributes)) \
	X(DSpContext_Release, (dsp_context context)) \
	X(DSpContext_SetState, (dsp_context context, unsigned long state))

#define X(name, parameters) static pascal long (*p_##name) parameters;
DSP_FUNCTIONS(X)
#undef X

static struct
{
	bool tried, ready;
	int count;
	struct
	{
		dsp_context context;
		struct dsp_attributes attributes;
	} modes[MAXIMUM_DISPLAY_MODES];
	/* the one the screen was put in */
	dsp_context reserved;
} dsp;

/* the screen as the program found it, while it is in another mode */
static SDL_DisplayMode found_mode;

static SDL_DisplayMode desktop_mode;

static const SDL_DisplayMode *screen_mode_read(void)
{
	GDHandle device = GetMainDevice();
	Rect bounds = (*device)->gdRect;

	memset(&desktop_mode, 0, sizeof(desktop_mode));
	desktop_mode.displayID = 1;
	desktop_mode.format = (*(*device)->gdPMap)->pixelSize == 16 ? SDL_PIXELFORMAT_XRGB1555 : SDL_PIXELFORMAT_XRGB8888;
	desktop_mode.w = bounds.right - bounds.left;
	desktop_mode.h = bounds.bottom - bounds.top;
	desktop_mode.pixel_density = 1.0f;
	return &desktop_mode;
}

static const SDL_DisplayMode *desktop_mode_read(void)
{
	return dsp.reserved ? &found_mode : screen_mode_read();
}

static void dsp_load(void)
{
	ConnectionID library, display_library;
	SymClass symbol_class;
	Str255 error_name;
	Ptr main_address, address;
	pascal OSErr (*display_id)(GDHandle device, unsigned long *display, Boolean main_if_failed);
	unsigned long display = 0;
	dsp_context context = NULL;
	long error;

	if (dsp.tried)
		return;
	dsp.tried = true;
	if (GetSharedLibrary((ConstStr63Param)"\pDrawSprocketLib", 'pwpc', 1, &library, &main_address, error_name) != noErr)
	{
		platform_log("the screen's modes: DrawSprocket is not installed");
		return;
	}
#define X(name, parameters) \
	{ \
		static const char text[] = #name; \
		Str255 pascal_name; \
		pascal_name[0] = sizeof(text) - 1; \
		memcpy(pascal_name + 1, text, sizeof(text) - 1); \
		if (FindSymbol(library, pascal_name, &address, &symbol_class) != noErr) \
			return; \
		p_##name = (pascal long (*) parameters)address; \
	}
	DSP_FUNCTIONS(X)
#undef X
	if ((GetSharedLibrary((ConstStr63Param)"\pDisplayLib", 'pwpc', 1, &display_library, &main_address, error_name) != noErr ||
		FindSymbol(display_library, (ConstStr255Param)"\pDMGetDisplayIDByGDevice", &address, &symbol_class) != noErr) &&
		(GetSharedLibrary((ConstStr63Param)"\pInterfaceLib", 'pwpc', 1, &display_library, &main_address, error_name) != noErr ||
		FindSymbol(display_library, (ConstStr255Param)"\pDMGetDisplayIDByGDevice", &address, &symbol_class) != noErr))
	{
		return;
	}
	display_id = (pascal OSErr (*)(GDHandle, unsigned long *, Boolean))address;
	if (display_id(GetMainDevice(), &display, true) != noErr || (error = p_DSpStartup()) != noErr)
		return;
	dsp.ready = true;
	for (error = p_DSpGetFirstContext(display, &context); error == noErr && context;
		error = p_DSpGetNextContext(context, &context))
	{
		struct dsp_attributes attributes;
		int index, place;

		memset(&attributes, 0, sizeof(attributes));
		if (p_DSpContext_GetAttributes(context, &attributes) != noErr || attributes.width < 640 ||
			attributes.height < 480 || !(attributes.display_depths & (16 | 32)))
			continue;
		/* (the larger first, as SDL lists them; one of each size, the one
		with more colors) */
		for (index = 0; index < dsp.count; index++)
		{
			if (dsp.modes[index].attributes.width == attributes.width &&
				dsp.modes[index].attributes.height == attributes.height)
				break;
		}
		if (index < dsp.count)
		{
			if ((attributes.display_depths & 32) > (dsp.modes[index].attributes.display_depths & 32))
			{
				dsp.modes[index].context = context;
				dsp.modes[index].attributes = attributes;
			}
			continue;
		}
		if (dsp.count == MAXIMUM_DISPLAY_MODES)
			continue;
		for (place = 0; place < dsp.count; place++)
			if (dsp.modes[place].attributes.width * dsp.modes[place].attributes.height < attributes.width * attributes.height)
				break;
		memmove(&dsp.modes[place + 1], &dsp.modes[place], (dsp.count - place) * sizeof(dsp.modes[0]));
		dsp.modes[place].context = context;
		dsp.modes[place].attributes = attributes;
		dsp.count++;
	}
	{
		char list[400];
		int index, used = 0;

		for (index = 0; index < dsp.count && used < (int)sizeof(list) - 24; index++)
			used += sprintf(list + used, " %lux%lu%s", dsp.modes[index].attributes.width,
				dsp.modes[index].attributes.height, dsp.modes[index].attributes.display_depths & 32 ? "" : " (16 bits)");
		platform_log("the screen's modes:%s", used ? list : " none");
	}
}

static void display_mode_restore(void)
{
	if (!dsp.reserved)
		return;
	p_DSpContext_SetState(dsp.reserved, DSP_INACTIVE);
	p_DSpContext_Release(dsp.reserved);
	dsp.reserved = NULL;
}

/* the screen in the mode of this size, or as it was found */
static void display_mode_set(int width, int height)
{
	const SDL_DisplayMode *now = screen_mode_read();
	struct dsp_attributes attributes;
	int index;
	long error;

	if (dsp.reserved && now->w == width && now->h == height)
		return;
	display_mode_restore();
	now = screen_mode_read();
	if (now->w == width && now->h == height)
		return;
	dsp_load();
	for (index = 0; index < dsp.count; index++)
	{
		if ((int)dsp.modes[index].attributes.width == width && (int)dsp.modes[index].attributes.height == height)
			break;
	}
	if (index == dsp.count)
		return;
	found_mode = *now;
	attributes = dsp.modes[index].attributes;
	attributes.color_needs = DSP_COLOR_NEEDED;
	attributes.color_table = NULL;
	attributes.options = 0;
	attributes.pages = 1;
	attributes.display_best = attributes.back_buffer_best = attributes.display_depths & 32 ? 32 : 16;
	attributes.display_depths = attributes.back_buffer_depths = attributes.display_best;
	error = p_DSpContext_Reserve(dsp.modes[index].context, &attributes);
	if (error == noErr)
	{
		error = p_DSpContext_SetState(dsp.modes[index].context, DSP_ACTIVE);
		/* (the warning: the screen is in the mode, and the monitor has not
		said that it can show it. Command-Q leads back) */
		if (error == noErr || error == DSP_CONFIRM_SWITCH)
			dsp.reserved = dsp.modes[index].context;
		else
			p_DSpContext_Release(dsp.modes[index].context);
	}
	now = screen_mode_read();
	platform_log("the screen: %dx%d asked for, error %ld, %dx%d now", width, height, error, now->w, now->h);
}

SDL_DisplayID SDL_GetPrimaryDisplay(void)
{
	return 1;
}

const SDL_DisplayMode *SDL_GetDesktopDisplayMode(SDL_DisplayID display)
{
	(void)display;
	return desktop_mode_read();
}

const SDL_DisplayMode *SDL_GetCurrentDisplayMode(SDL_DisplayID display)
{
	(void)display;
	return screen_mode_read();
}

enum
{
	TITLE_BAR_HEIGHT = 22,
};

bool SDL_GetDisplayUsableBounds(SDL_DisplayID display, SDL_Rect *bounds)
{
	const SDL_DisplayMode *mode = desktop_mode_read();

	(void)display;
	bounds->x = 0;
	bounds->y = GetMBarHeight() + TITLE_BAR_HEIGHT;
	bounds->w = mode->w;
	bounds->h = mode->h - bounds->y;
	return true;
}

SDL_DisplayMode **SDL_GetFullscreenDisplayModes(SDL_DisplayID display, int *count)
{
	const SDL_DisplayMode *desktop = desktop_mode_read();
	SDL_DisplayMode **result, *modes;
	int index, total;

	(void)display;
	dsp_load();
	total = dsp.count ? dsp.count : 1;
	result = calloc(1, (total + 1) * sizeof(*result) + total * sizeof(**result));
	if (!result)
	{
		SDL_SetError("out of memory");
		return NULL;
	}
	modes = (SDL_DisplayMode *)(result + total + 1);
	for (index = 0; index < total; index++)
	{
		result[index] = &modes[index];
		modes[index] = *desktop;
		if (dsp.count)
		{
			modes[index].w = (int)dsp.modes[index].attributes.width;
			modes[index].h = (int)dsp.modes[index].attributes.height;
		}
	}
	if (count)
		*count = total;
	return result;
}

/* the smallest at least as large, else the screen's own */
bool SDL_GetClosestFullscreenDisplayMode(SDL_DisplayID display, int width, int height, float refresh_rate,
	bool high_density, SDL_DisplayMode *closest)
{
	int index;

	(void)display;
	(void)refresh_rate;
	(void)high_density;
	*closest = *desktop_mode_read();
	dsp_load();
	for (index = dsp.count - 1; index >= 0; index--)
	{
		if ((int)dsp.modes[index].attributes.width >= width && (int)dsp.modes[index].attributes.height >= height)
		{
			closest->w = (int)dsp.modes[index].attributes.width;
			closest->h = (int)dsp.modes[index].attributes.height;
			break;
		}
	}
	return true;
}

/* ---------- events: a queue */

enum
{
	EVENT_QUEUE_SIZE = 256
};

static SDL_Event event_queue[EVENT_QUEUE_SIZE];
static int event_head;
static int event_count;

bool SDL_PushEvent(SDL_Event *event)
{
	if (event_count >= EVENT_QUEUE_SIZE)
		return false;
	event_queue[(event_head + event_count) % EVENT_QUEUE_SIZE] = *event;
	event_count++;
	return true;
}

extern int benchmark_running;
void retro_benchmark_quit(void);

static void event_push(SDL_EventType type, SDL_Event *event)
{
	/* (the benchmark plays by itself: a mouse that is touched does not turn
	its camera) */
	if (benchmark_running && type >= SDL_EVENT_KEY_DOWN && type <= SDL_EVENT_MOUSE_WHEEL)
		return;
	event->type = type;
	event->common.timestamp = SDL_GetTicksNS();
	SDL_PushEvent(event);
}

/* ---------- the window */

struct SDL_Window
{
	WindowPtr handle;
	SDL_WindowFlags flags;
	SDL_PropertiesID properties;
	SDL_DisplayMode fullscreen_mode;
	bool fullscreen_mode_set;
	Str255 title;
	int width, height;
	/* the windowed place, while fullscreen */
	Rect windowed;
	/* relative mouse mode: where the pointer is kept */
	bool relative;
	bool grabbed;
	Point last;
};

static SDL_Window *the_window;
static bool in_front = true;
static struct agl_context_record *the_context;
static SndChannelPtr the_channel;

static void drawable_set(SDL_Window *window);
static void opengl_close(void);
static void sound_close(void);

/* the menu bar's room given to the window, or taken back (a game of the
time's way: the bar's height nothing, and its strip in the desktop) */
static void menu_bar_show(bool shown)
{
	static short height;
	static RgnHandle strip;
	const SDL_DisplayMode *mode = screen_mode_read();

	if (!shown && !strip)
	{
		height = GetMBarHeight();
		strip = NewRgn();
		SetRectRgn(strip, 0, 0, (short)mode->w, height);
		LMSetMBarHeight(0);
		UnionRgn(GetGrayRgn(), strip, GetGrayRgn());
	}
	else if (shown && strip)
	{
		LMSetMBarHeight(height);
		DiffRgn(GetGrayRgn(), strip, GetGrayRgn());
		DisposeRgn(strip);
		strip = NULL;
		DrawMenuBar();
	}
}

/* the Palette Manager's (InterfaceLib has them; the toolchain's headers not) */
extern pascal short HasDepth(GDHandle device, short depth, short which, short flags);
extern pascal OSErr SetDepth(GDHandle device, short depth, short which, short flags);

/* the screen's colors as they were, once changed */
static short desktop_depth;

/* millions of colors while the game runs: with thousands on the screen the
cards give a depth buffer of 16 bits and no stencil */
static void screen_colors(void)
{
	GDHandle device = GetMainDevice();
	short depth = (**(**device).gdPMap).pixelSize;

	if (depth >= 32 || !HasDepth(device, 32, 1, 1))
		return;
	if (SetDepth(device, 32, 1, 1) == noErr)
	{
		desktop_depth = depth;
		platform_log("the screen was put from %d to 32 bits a pixel", depth);
	}
}

/* the screen as it was found: also where the program ends without closing
its window (port/macos9/src/system.c) */
void macos9_screen_restore(void)
{
	/* (a channel left open calls audio_played after the program's memory is
	gone, and the Mac stops) */
	sound_close();
	/* (OpenGL and the window go first: they are of the screen's mode) */
	opengl_close();
	if (the_window && the_window->handle)
	{
		DisposeWindow(the_window->handle);
		the_window->handle = NULL;
	}
	menu_bar_show(true);
	display_mode_restore();
	if (dsp.ready)
		p_DSpShutdown();
	dsp.ready = false;
	dsp.count = 0;
	if (desktop_depth)
		SetDepth(GetMainDevice(), desktop_depth, 1, 1);
	desktop_depth = 0;
}

/* the window made at its place: with a title bar, or the whole screen */
static bool window_open(SDL_Window *window, const Rect *bounds, bool fullscreen)
{
	WindowPtr old = window->handle;
	RGBColor black = { 0, 0, 0 };
	Rect inside = { 0, 0, (short)(bounds->bottom - bounds->top), (short)(bounds->right - bounds->left) };

	window->handle = NewCWindow(NULL, bounds, window->title, true, fullscreen ? plainDBox : noGrowDocProc,
		(WindowPtr)-1L, !fullscreen, 0);
	if (!window->handle)
	{
		window->handle = old;
		return SDL_SetError("cannot create the window");
	}
	window->width = inside.right;
	window->height = inside.bottom;
	SetPort((GrafPtr)window->handle);
	RGBBackColor(&black);
	EraseRect(&inside);
	/* (OpenGL draws into the new one before the old one goes) */
	drawable_set(window);
	if (old)
		DisposeWindow(old);
	SelectWindow(window->handle);
	return true;
}

static bool fullscreen_apply(SDL_Window *window, bool fullscreen)
{
	bool was = (window->flags & SDL_WINDOW_FULLSCREEN) != 0;
	const SDL_DisplayMode *mode;
	Rect screen;

	if (!fullscreen && !was)
		return true;
	if (fullscreen)
	{
		mode = window->fullscreen_mode_set ? &window->fullscreen_mode : desktop_mode_read();
		display_mode_set(mode->w, mode->h);
	}
	else
	{
		display_mode_restore();
	}
	mode = screen_mode_read();
	if (fullscreen && was && window->width == mode->w && window->height == mode->h)
		return true;
	/* (the menu bar's strip is as wide as the screen) */
	menu_bar_show(true);
	menu_bar_show(!fullscreen);
	SetRect(&screen, 0, 0, (short)mode->w, (short)mode->h);
	if (!window_open(window, fullscreen ? &screen : &window->windowed, fullscreen))
	{
		menu_bar_show(fullscreen);
		return false;
	}
	if (fullscreen)
		window->flags |= SDL_WINDOW_FULLSCREEN;
	else
		window->flags &= ~SDL_WINDOW_FULLSCREEN;
	return true;
}

SDL_Window *SDL_CreateWindow(const char *title, int width, int height, SDL_WindowFlags flags)
{
	const char *fixed = retro_sdl_hint(RETRO_SDL_HINT_GL_FIXED_SIZE);
	SDL_Window *window;
	SDL_Rect usable;

	macos9_application_start();
	if (the_window)
	{
		SDL_SetError("one window only");
		return NULL;
	}
	window = calloc(1, sizeof(*window));
	if (!window)
	{
		SDL_SetError("out of memory");
		return NULL;
	}
	if (flags & SDL_WINDOW_OPENGL)
		screen_colors();
	if (fixed)
		sscanf(fixed, "%dx%d", &width, &height);
	SDL_GetDisplayUsableBounds(1, &usable);
	if (width > usable.w)
		width = usable.w;
	if (height > usable.h)
		height = usable.h;
	window->flags = flags & SDL_WINDOW_OPENGL;
	window->title[0] = (unsigned char)(strlen(title) < 255 ? strlen(title) : 255);
	memcpy(window->title + 1, title, window->title[0]);
	window->windowed.left = (short)(usable.x + (usable.w - width) / 2);
	window->windowed.top = (short)(usable.y + (usable.h - height) / 3);
	window->windowed.right = (short)(window->windowed.left + width);
	window->windowed.bottom = (short)(window->windowed.top + height);
	if (!window_open(window, &window->windowed, false))
	{
		free(window);
		return NULL;
	}
	window->properties = SDL_CreateProperties();
	the_window = window;
	if (flags & SDL_WINDOW_FULLSCREEN)
		fullscreen_apply(window, true);
	return window;
}

void SDL_DestroyWindow(SDL_Window *window)
{
	if (!window)
		return;
	macos9_screen_restore();
	window->relative = false;
	SDL_ShowCursor();
	if (window->handle)
		DisposeWindow(window->handle);
	SDL_DestroyProperties(window->properties);
	if (the_window == window)
		the_window = NULL;
	free(window);
}

SDL_WindowFlags SDL_GetWindowFlags(SDL_Window *window)
{
	SDL_WindowFlags flags;

	if (!window)
		return 0;
	flags = window->flags;
	if (in_front)
		flags |= SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
	if (window->relative)
		flags |= SDL_WINDOW_MOUSE_RELATIVE_MODE;
	if (window->grabbed)
		flags |= SDL_WINDOW_MOUSE_GRABBED;
	return flags;
}

SDL_PropertiesID SDL_GetWindowProperties(SDL_Window *window)
{
	return window ? window->properties : 0;
}

bool SDL_GetWindowSize(SDL_Window *window, int *width, int *height)
{
	if (!window)
		return SDL_SetError("no window");
	if (width)
		*width = window->width;
	if (height)
		*height = window->height;
	return true;
}

bool SDL_GetWindowSizeInPixels(SDL_Window *window, int *width, int *height)
{
	return SDL_GetWindowSize(window, width, height);
}

float SDL_GetWindowPixelDensity(SDL_Window *window)
{
	(void)window;
	return 1.0f;
}

bool SDL_SetWindowSize(SDL_Window *window, int width, int height)
{
	Rect inside;

	if (!window)
		return SDL_SetError("no window");
	if (window->flags & SDL_WINDOW_FULLSCREEN)
		return true;
	SizeWindow(window->handle, (short)width, (short)height, false);
	window->width = width;
	window->height = height;
	window->windowed.right = (short)(window->windowed.left + width);
	window->windowed.bottom = (short)(window->windowed.top + height);
	SetPort((GrafPtr)window->handle);
	SetRect(&inside, 0, 0, (short)width, (short)height);
	EraseRect(&inside);
	drawable_set(window);
	return true;
}

SDL_DisplayID SDL_GetDisplayForWindow(SDL_Window *window)
{
	(void)window;
	return 1;
}

bool SDL_SetWindowFullscreenMode(SDL_Window *window, const SDL_DisplayMode *mode)
{
	if (!window)
		return SDL_SetError("no window");
	window->fullscreen_mode_set = mode != NULL;
	if (mode)
		window->fullscreen_mode = *mode;
	return !(window->flags & SDL_WINDOW_FULLSCREEN) || fullscreen_apply(window, true);
}

const SDL_DisplayMode *SDL_GetWindowFullscreenMode(SDL_Window *window)
{
	return window && window->fullscreen_mode_set ? &window->fullscreen_mode : NULL;
}

bool SDL_SetWindowFullscreen(SDL_Window *window, bool fullscreen)
{
	return window ? fullscreen_apply(window, fullscreen) : SDL_SetError("no window");
}

bool SDL_SetWindowIcon(SDL_Window *window, SDL_Surface *icon)
{
	(void)window;
	(void)icon;
	return SDL_SetError("a window has no icon here");
}

SDL_Window *SDL_GetKeyboardFocus(void)
{
	return in_front ? the_window : NULL;
}

/* ---------- the pointer */

struct SDL_Cursor
{
	int unused;
};

static bool cursor_shown = true;

/* (relative mouse mode hides the pointer whatever was asked, as SDL's) */
static void cursor_apply(bool shown)
{
	static bool applied = true;

	if (shown == applied)
		return;
	if (shown)
		ShowCursor();
	else
		HideCursor();
	applied = shown;
}

/* the pointer put at a place of the screen: the system's own variables of
where the mouse is, and that it moved */
static void pointer_move(Point place)
{
	*(volatile Point *)0x0828 = place; /* MTemp */
	*(volatile Point *)0x082C = place; /* RawMouse */
	*(volatile unsigned char *)0x08CE = *(volatile unsigned char *)0x08CF; /* CrsrNew, from CrsrCouple */
}

static Point window_center(SDL_Window *window)
{
	Point center;

	center.h = (short)(window->width / 2);
	center.v = (short)(window->height / 2);
	return center;
}

static void pointer_move_in(SDL_Window *window, Point place)
{
	SetPort((GrafPtr)window->handle);
	LocalToGlobal(&place);
	pointer_move(place);
}

bool SDL_SetWindowRelativeMouseMode(SDL_Window *window, bool enabled)
{
	if (!window)
		return SDL_SetError("no window");
	if (enabled && !window->relative)
		pointer_move_in(window, window_center(window));
	window->relative = enabled;
	cursor_apply(cursor_shown && !enabled);
	return true;
}

bool SDL_SetWindowMouseGrab(SDL_Window *window, bool grabbed)
{
	if (!window)
		return SDL_SetError("no window");
	window->grabbed = grabbed;
	return true;
}

void SDL_WarpMouseInWindow(SDL_Window *window, float x, float y)
{
	Point place;

	if (!window)
		window = the_window;
	if (!window)
		return;
	place.h = (short)x;
	place.v = (short)y;
	window->last = place;
	pointer_move_in(window, place);
}

SDL_Cursor *SDL_GetDefaultCursor(void)
{
	static SDL_Cursor arrow;

	return &arrow;
}

SDL_Cursor *SDL_CreateColorCursor(SDL_Surface *surface, int hot_x, int hot_y)
{
	(void)surface;
	(void)hot_x;
	(void)hot_y;
	SDL_SetError("colour pointers are not supported");
	return NULL;
}

void SDL_DestroyCursor(SDL_Cursor *cursor)
{
	(void)cursor;
}

bool SDL_SetCursor(SDL_Cursor *cursor)
{
	(void)cursor;
	return true;
}

bool SDL_ShowCursor(void)
{
	cursor_shown = true;
	cursor_apply(!the_window || !the_window->relative);
	return true;
}

bool SDL_HideCursor(void)
{
	cursor_shown = false;
	cursor_apply(false);
	return true;
}

bool SDL_CursorVisible(void)
{
	return cursor_shown;
}

/* ---------- what the player does */

/* the Mac keyboard's codes to SDL's */
static const unsigned char scancodes[128] =
{
	SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_F, SDL_SCANCODE_H, SDL_SCANCODE_G, SDL_SCANCODE_Z,
	SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_V, SDL_SCANCODE_NONUSBACKSLASH, SDL_SCANCODE_B, SDL_SCANCODE_Q,
	SDL_SCANCODE_W, SDL_SCANCODE_E, SDL_SCANCODE_R, SDL_SCANCODE_Y, SDL_SCANCODE_T, SDL_SCANCODE_1, SDL_SCANCODE_2,
	SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_6, SDL_SCANCODE_5, SDL_SCANCODE_EQUALS, SDL_SCANCODE_9,
	SDL_SCANCODE_7, SDL_SCANCODE_MINUS, SDL_SCANCODE_8, SDL_SCANCODE_0, SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_O,
	SDL_SCANCODE_U, SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_I, SDL_SCANCODE_P, SDL_SCANCODE_RETURN, SDL_SCANCODE_L,
	SDL_SCANCODE_J, SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_K, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_BACKSLASH,
	SDL_SCANCODE_COMMA, SDL_SCANCODE_SLASH, SDL_SCANCODE_N, SDL_SCANCODE_M, SDL_SCANCODE_PERIOD, SDL_SCANCODE_TAB,
	SDL_SCANCODE_SPACE, SDL_SCANCODE_GRAVE, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_ESCAPE, 0,
	SDL_SCANCODE_LGUI, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_CAPSLOCK, SDL_SCANCODE_LALT, SDL_SCANCODE_LCTRL,
	SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_RCTRL, 0, 0, SDL_SCANCODE_KP_PERIOD, 0,
	SDL_SCANCODE_KP_MULTIPLY, 0, SDL_SCANCODE_KP_PLUS, 0, SDL_SCANCODE_NUMLOCKCLEAR, 0, 0, 0, SDL_SCANCODE_KP_DIVIDE,
	SDL_SCANCODE_KP_ENTER, 0, SDL_SCANCODE_KP_MINUS, 0, 0, SDL_SCANCODE_KP_EQUALS, SDL_SCANCODE_KP_0,
	SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_2, SDL_SCANCODE_KP_3, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_6,
	SDL_SCANCODE_KP_7, 0, SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_9, 0, 0, 0, SDL_SCANCODE_F5, SDL_SCANCODE_F6,
	SDL_SCANCODE_F7, SDL_SCANCODE_F3, SDL_SCANCODE_F8, SDL_SCANCODE_F9, 0, SDL_SCANCODE_F11, 0,
	SDL_SCANCODE_PRINTSCREEN, 0, SDL_SCANCODE_SCROLLLOCK, 0, SDL_SCANCODE_F10, 0, SDL_SCANCODE_F12, 0,
	SDL_SCANCODE_PAUSE, SDL_SCANCODE_INSERT, SDL_SCANCODE_HOME, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_DELETE,
	SDL_SCANCODE_F4, SDL_SCANCODE_END, SDL_SCANCODE_F2, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_F1, SDL_SCANCODE_LEFT,
	SDL_SCANCODE_RIGHT, SDL_SCANCODE_DOWN, SDL_SCANCODE_UP, 0,
};

static unsigned char keys_down[16];

static void key_push(int code, bool down)
{
	SDL_Event event;

	if (!scancodes[code])
		return;
	memset(&event, 0, sizeof(event));
	event.key.windowID = 1;
	event.key.scancode = scancodes[code];
	event.key.key = SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, true);
	event.key.raw = (Uint16)code;
	event.key.down = down;
	event_push(down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, &event);
}

/* the keyboard as it is, against as it was: every key at once, the modifiers
among them, which the Event Manager's events have not */
static void quit_push(void);

enum
{
	KEY_Q = 12,
	KEY_COMMAND = 55,
};

static void keys_read(void)
{
	unsigned char now[16];
	static bool quit_held;
	bool quit;
	int code;

	if (in_front)
		GetKeys(now);
	else
		memset(now, 0, sizeof(now));
	for (code = 0; code < 128; code++)
	{
		int bit = 1 << (code & 7);

		if ((now[code >> 3] ^ keys_down[code >> 3]) & bit)
			key_push(code, (now[code >> 3] & bit) != 0);
	}
	memcpy(keys_down, now, sizeof(keys_down));
	/* (Command-Q here too: the event of a key pressed while others are held,
	or in a long frame, does not always come) */
	quit = (now[KEY_COMMAND >> 3] >> (KEY_COMMAND & 7) & 1) && (now[KEY_Q >> 3] >> (KEY_Q & 7) & 1);
	if (quit && !quit_held)
		quit_push();
	quit_held = quit;
}

static bool key_held(int code)
{
	return (keys_down[code >> 3] >> (code & 7)) & 1;
}

/* (the mouse has one button: with Control held it is the right one) */
static void mouse_button(bool down, Point place)
{
	static Uint8 pressed;
	SDL_Event event;

	if (down)
		pressed = key_held(0x3B) ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
	else if (!pressed)
		return;
	SetPort((GrafPtr)the_window->handle);
	GlobalToLocal(&place);
	memset(&event, 0, sizeof(event));
	event.button.windowID = 1;
	event.button.button = pressed;
	event.button.down = down;
	event.button.clicks = 1;
	event.button.x = place.h;
	event.button.y = place.v;
	event_push(down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, &event);
	if (!down)
		pressed = 0;
}

static void mouse_read(void)
{
	SDL_Window *window = the_window;
	SDL_Event event;
	Point place, from;

	if (!window || !in_front)
		return;
	SetPort((GrafPtr)window->handle);
	GetMouse(&place);
	from = window->relative ? window_center(window) : window->last;
	if (place.h == from.h && place.v == from.v)
		return;
	memset(&event, 0, sizeof(event));
	event.motion.windowID = 1;
	event.motion.x = place.h;
	event.motion.y = place.v;
	event.motion.xrel = place.h - from.h;
	event.motion.yrel = place.v - from.v;
	event_push(SDL_EVENT_MOUSE_MOTION, &event);
	if (window->relative)
		pointer_move_in(window, from);
	else
		window->last = place;
}

static void front_changed(bool front)
{
	SDL_Event event;

	if (front == in_front)
		return;
	in_front = front;
	memset(&event, 0, sizeof(event));
	event.window.windowID = 1;
	event_push(front ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST, &event);
	/* another program needs its menus, the pointer, the screen as it was,
	and what the game's window covers */
	if (the_window && the_window->handle && (the_window->flags & SDL_WINDOW_FULLSCREEN))
	{
		if (!front)
		{
			drawable_set(NULL);
			HideWindow(the_window->handle);
			menu_bar_show(true);
			display_mode_restore();
			DrawMenuBar();
		}
		else
		{
			RGBColor black = { 0, 0, 0 };
			Rect inside = { 0, 0, (short)the_window->height, (short)the_window->width };

			display_mode_set(the_window->width, the_window->height);
			menu_bar_show(false);
			MoveWindow(the_window->handle, 0, 0, true);
			ShowWindow(the_window->handle);
			SetPort((GrafPtr)the_window->handle);
			RGBBackColor(&black);
			EraseRect(&inside);
			drawable_set(the_window);
		}
		platform_log("the game is %s", front ? "in front again" : "behind another program");
	}
	if (front)
		cursor_apply(cursor_shown && (!the_window || !the_window->relative));
	else
		cursor_apply(true);
}

static void quit_push(void)
{
	SDL_Event event;

	retro_benchmark_quit();
	memset(&event, 0, sizeof(event));
	event_push(SDL_EVENT_QUIT, &event);
}

void macos9_quit_ask(void)
{
	quit_push();
}

static void mouse_down(const EventRecord *record)
{
	WindowPtr window;
	Rect limits = (**GetMainDevice()).gdRect;

	switch (FindWindow(record->where, &window))
	{
	case inContent:
		if (window != FrontWindow())
			SelectWindow(window);
		else if (the_window && window == the_window->handle)
			mouse_button(true, record->where);
		break;
	case inDrag:
		DragWindow(window, record->where, &limits);
		if (the_window && window == the_window->handle)
		{
			Point corner = { 0, 0 };

			SetPort((GrafPtr)window);
			LocalToGlobal(&corner);
			SetRect(&the_window->windowed, corner.h, corner.v, (short)(corner.h + the_window->width),
				(short)(corner.v + the_window->height));
			drawable_set(the_window);
		}
		break;
	case inMenuBar:
		cursor_apply(true);
		macos9_menu_choose(MenuSelect(record->where));
		cursor_apply(cursor_shown && (!the_window || !the_window->relative));
		break;
	case inGoAway:
		if (TrackGoAway(window, record->where))
			quit_push();
		break;
	case inSysWindow:
		SystemClick((EventRecord *)record, window);
		break;
	default:
		break;
	}
}

void SDL_PumpEvents(void)
{
	static bool focus_told;
	EventRecord record;

	/* (a program that opens in front hears nothing of it: the game takes a
	gamepad's buttons only in a window that has the focus) */
	if (the_window && in_front && !focus_told)
	{
		SDL_Event event;

		focus_told = true;
		memset(&event, 0, sizeof(event));
		event_push(SDL_EVENT_WINDOW_FOCUS_GAINED, &event);
	}
	/* (behind another program, the time is mostly that program's) */
	while (WaitNextEvent(everyEvent, &record, in_front ? 0 : 1, NULL))
	{
		switch (record.what)
		{
		case mouseDown:
			keys_read();
			mouse_down(&record);
			break;
		case mouseUp:
			if (the_window)
				mouse_button(false, record.where);
			break;
		case keyDown:
			if ((record.modifiers & cmdKey) && ((record.message & charCodeMask) | 0x20) == 'q')
				quit_push();
			break;
		case updateEvt:
			BeginUpdate((WindowPtr)record.message);
			EndUpdate((WindowPtr)record.message);
			break;
		case osEvt:
			if ((record.message >> 24 & 0xFF) == suspendResumeMessage)
				front_changed((record.message & resumeFlag) != 0);
			break;
		case kHighLevelEvent:
			macos9_apple_event(&record);
			break;
		default:
			break;
		}
	}
	keys_read();
	mouse_read();
	macos9_pads_pump();
}

bool SDL_PollEvent(SDL_Event *event)
{
	SDL_PumpEvents();
	if (!event_count)
		return false;
	if (event)
	{
		*event = event_queue[event_head];
		event_head = (event_head + 1) % EVENT_QUEUE_SIZE;
		event_count--;
	}
	return true;
}

/* ---------- text input (the keys come as keys: no input method) */

static bool text_input_active;

bool SDL_StartTextInputWithProperties(SDL_Window *window, SDL_PropertiesID properties)
{
	(void)window;
	(void)properties;
	text_input_active = true;
	return true;
}

bool SDL_StopTextInput(SDL_Window *window)
{
	(void)window;
	text_input_active = false;
	return true;
}

bool SDL_TextInputActive(SDL_Window *window)
{
	(void)window;
	return text_input_active;
}

bool SDL_HasScreenKeyboardSupport(void)
{
	return false;
}

/* ---------- OpenGL through AGL */

enum
{
	AGL_NONE = 0, AGL_RGBA = 4, AGL_DOUBLEBUFFER = 5, AGL_RED_SIZE = 8, AGL_GREEN_SIZE = 9, AGL_BLUE_SIZE = 10,
	AGL_ALPHA_SIZE = 11, AGL_PIXEL_SIZE = 50, AGL_DEPTH_SIZE = 12, AGL_STENCIL_SIZE = 13, AGL_NO_RECOVERY = 72, AGL_ACCELERATED = 73,
	AGL_SWAP_INTERVAL = 222, AGL_VIDEO_MEMORY = 120, AGL_TEXTURE_MEMORY = 121,
};

typedef struct agl_format_record *agl_format;
typedef struct agl_context_record *agl_context;

#define AGL_FUNCTIONS(X) \
	X(agl_format, aglChoosePixelFormat, (const void *devices, int count, const int *attributes)) \
	X(void, aglDestroyPixelFormat, (agl_format format)) \
	X(unsigned char, aglDescribePixelFormat, (agl_format format, int attribute, int *value)) \
	X(agl_context, aglCreateContext, (agl_format format, agl_context share)) \
	X(unsigned char, aglDestroyContext, (agl_context context)) \
	X(unsigned char, aglSetDrawable, (agl_context context, CGrafPtr drawable)) \
	X(unsigned char, aglUpdateContext, (agl_context context)) \
	X(unsigned char, aglSetCurrentContext, (agl_context context)) \
	X(void, aglSwapBuffers, (agl_context context)) \
	X(unsigned char, aglSetInteger, (agl_context context, int name, const int *values)) \
	X(int, aglGetError, (void)) \
	X(void *, aglQueryRendererInfo, (const void *devices, int count)) \
	X(void, aglDestroyRendererInfo, (void *information)) \
	X(void *, aglNextRendererInfo, (void *information)) \
	X(unsigned char, aglDescribeRenderer, (void *information, int property, int *value))

#define X(type, name, parameters) static type (*p_##name) parameters;
AGL_FUNCTIONS(X)
#undef X

static ConnectionID opengl_library;
static bool opengl_loaded;

static struct
{
	int red, green, blue, alpha, depth, stencil;
} gl_attributes = { 8, 8, 8, 0, 24, 8 };

/* (a symbol of a shared library is a transition vector, which is what the
compiler calls through) */
static void *opengl_symbol(const char *name)
{
	Str255 pascal_name;
	SymClass symbol_class;
	Ptr address = NULL;

	pascal_name[0] = (unsigned char)strlen(name);
	memcpy(pascal_name + 1, name, pascal_name[0]);
	return FindSymbol(opengl_library, pascal_name, &address, &symbol_class) == noErr ? (void *)address : NULL;
}

static bool opengl_load(void)
{
	Ptr main_address;
	Str255 error_name;
	OSErr error;

	if (opengl_loaded)
		return true;
	error = GetSharedLibrary((ConstStr63Param)"\pOpenGLLibrary", 'pwpc', 1, &opengl_library, &main_address, error_name);
	if (error != noErr)
		return SDL_SetError("OpenGL is not installed (OpenGLLibrary: error %d)", error);
#define X(type, name, parameters) \
	p_##name = (type (*) parameters)opengl_symbol(#name); \
	if (!p_##name) \
		return SDL_SetError("OpenGL has no %s", #name);
	AGL_FUNCTIONS(X)
#undef X
	opengl_loaded = true;
	return true;
}

static void drawable_set(SDL_Window *window)
{
	if (!the_context)
		return;
	/* (NULL: what is drawn goes nowhere, and the textures stay) */
	p_aglSetDrawable(the_context, window ? (CGrafPtr)window->handle : NULL);
	if (window)
		p_aglUpdateContext(the_context);
	p_aglSetCurrentContext(the_context);
}

static void opengl_close(void)
{
	if (!the_context)
		return;
	p_aglSetCurrentContext(NULL);
	p_aglSetDrawable(the_context, NULL);
	p_aglDestroyContext(the_context);
	the_context = NULL;
}

bool SDL_GL_SetAttribute(SDL_GLAttr attribute, int value)
{
	switch (attribute)
	{
	case SDL_GL_RED_SIZE: gl_attributes.red = value; break;
	case SDL_GL_GREEN_SIZE: gl_attributes.green = value; break;
	case SDL_GL_BLUE_SIZE: gl_attributes.blue = value; break;
	case SDL_GL_ALPHA_SIZE: gl_attributes.alpha = value; break;
	case SDL_GL_DEPTH_SIZE: gl_attributes.depth = value; break;
	case SDL_GL_STENCIL_SIZE: gl_attributes.stencil = value; break;
	case SDL_GL_FLOATBUFFERS:
		if (value)
			return SDL_SetError("no floating point buffers");
		break;
	default:
		break;
	}
	return true;
}

static int hint_number(const char *name, int value)
{
	const char *hint = retro_sdl_hint(name);

	return hint && atoi(hint) > value ? atoi(hint) : value;
}

/* before anything is drawn: without OpenGL there is nothing to draw with, and
without a card that speeds it up a picture takes many seconds. (An alert has
room for 255 characters) */
void macos9_opengl_check(void)
{
	void *first, *information;
	int fast = 0;

	if (!opengl_load())
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Halo", "Halo needs OpenGL 1.2, which is not installed or is turned "
			"off.\n\nMac OS 9.1 and later come with it: look for the OpenGL extensions in the Extensions Manager.", NULL);
		ExitToShell();
	}
	first = p_aglQueryRendererInfo(NULL, 0);
	for (information = first; information; information = p_aglNextRendererInfo(information))
	{
		int accelerated = 0;

		p_aglDescribeRenderer(information, AGL_ACCELERATED, &accelerated);
		fast |= accelerated;
	}
	if (first)
		p_aglDestroyRendererInfo(first);
	if (!fast)
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Halo", "OpenGL found no 3D card in this Mac, so Halo will be too slow "
			"to play.\n\nIf there is one, look for its extensions (such as ATI Radeon 3D Accelerator) in the Extensions "
			"Manager.", NULL);
}

extern unsigned long retro_gl_texture_memory;

/* the memory of the card, for what the textures may take of it
(retro_textures.c): what the driver says is for textures, and no more than the
window's two buffers and its depth leave */
static void memory_find(SDL_Window *window)
{
	void *first = p_aglQueryRendererInfo(NULL, 0), *information;
	unsigned long buffers = (unsigned long)window->width * window->height * 12, most = 0;
	long machine = 0, version = 0, memory = 0;

	/* (for who reads the log: which Mac it was) */
	Gestalt('mach', &machine);
	Gestalt('sysv', &version);
	Gestalt('ram ', &memory);
	platform_log("this Mac: machine %ld, Mac OS %lx.%lx.%lx, %ld MB of memory", machine, version >> 8 & 0xff, version >> 4 & 15,
		version & 15, memory >> 20);

	for (information = first; information; information = p_aglNextRendererInfo(information))
	{
		int accelerated = 0, video = 0, texture = 0;
		unsigned long left;

		p_aglDescribeRenderer(information, AGL_ACCELERATED, &accelerated);
		p_aglDescribeRenderer(information, AGL_VIDEO_MEMORY, &video);
		p_aglDescribeRenderer(information, AGL_TEXTURE_MEMORY, &texture);
		platform_log("OpenGL: a renderer: accelerated %d, video memory %d KB, for textures %d KB", accelerated,
			video / 1024, texture / 1024);
		if (!accelerated || video <= 0)
			continue;
		/* (a quarter is the driver's: the desktop's own screen, vertices,
		what falls between textures. Told all of it, ATI's still sent every
		texture again every frame) */
		left = (unsigned long)video / 4 * 3;
		left = left > buffers + (4UL << 20) ? left - buffers : 4UL << 20;
		if (texture > 0 && (unsigned long)texture < left)
			left = (unsigned long)texture;
		if (left > most)
			most = left;
	}
	if (first)
		p_aglDestroyRendererInfo(first);
	retro_gl_texture_memory = most;
}

/* what display.old_card_detail's "auto" is here (port/retro_gl): 2 all, 1
reduced, 0 low. A G3's processor does all of the vertices' work, without the
G4's vector unit in ATI's driver either */
static unsigned long processor_find(long *processor)
{
	long clock = 0;

	/* (Gestalt's native processor, 0x10C the first G4; its clock, in Hz) */
	*processor = 0;
	Gestalt('cput', processor);
	Gestalt('pclk', &clock);
	return (unsigned long)clock / 1000000;
}

/* for the sound (dsound_sdl.c), before there is a card */
int retro_machine_slow(void)
{
	long processor;

	return processor_find(&processor) < 600 || processor < 0x010C;
}

int retro_machine_detail(void)
{
	long processor;
	unsigned long megahertz = processor_find(&processor);
	int detail;
	bool small_card = retro_gl_texture_memory && retro_gl_texture_memory <= 16UL << 20;

	if (processor < 0x010C)
		detail = megahertz < 500 || small_card ? 0 : 1;
	else
		detail = megahertz < 600 || small_card ? 1 : 2;
	platform_log("this Mac: processor %lx at %lu MHz, %lu KB for textures: %s detail", processor, megahertz,
		retro_gl_texture_memory / 1024, detail == 2 ? "full" : detail ? "reduced" : "low");
	return detail;
}

SDL_GLContext SDL_GL_CreateContext(SDL_Window *window)
{
	int depth = hint_number(RETRO_SDL_HINT_GL_MINIMUM_DEPTH, gl_attributes.depth);
	int stencil = hint_number(RETRO_SDL_HINT_GL_MINIMUM_STENCIL, gl_attributes.stencil);
	static const struct
	{
		/* (the depth wanted at least; 0: what the hint asked) */
		int depth;
		bool stencil, accelerated;
		int pixel;
	} tries[] =
	{
		{ 24, true, true, 0 }, { 24, false, true, 0 }, { 24, false, true, 32 }, { 0, true, true, 0 },
		{ 0, true, true, 32 }, { 0, false, true, 0 }, { 0, false, true, 32 }, { 16, false, true, 0 },
		{ 16, false, false, 0 },
	};
	agl_format format = NULL;
	int attempt;

	if (!window || !opengl_load())
		return NULL;
	/* the card's, with what was asked; then with less, whichever the card
	has: depth is missed more than the stencil. Then whatever draws, Apple's
	software among it */
	for (attempt = 0; attempt < (int)(sizeof(tries) / sizeof(*tries)) && !format; attempt++)
	{
		int attributes[24], count = 0, found_depth = 0, found_stencil = 0;

		attributes[count++] = AGL_RGBA;
		attributes[count++] = AGL_DOUBLEBUFFER;
		attributes[count++] = AGL_DEPTH_SIZE;
		attributes[count++] = tries[attempt].depth ? tries[attempt].depth : depth;
		if (tries[attempt].stencil)
		{
			attributes[count++] = AGL_STENCIL_SIZE;
			attributes[count++] = stencil ? stencil : 1;
		}
		if (tries[attempt].pixel)
		{
			attributes[count++] = AGL_PIXEL_SIZE;
			attributes[count++] = tries[attempt].pixel;
		}
		if (tries[attempt].accelerated)
		{
			attributes[count++] = AGL_ACCELERATED;
			attributes[count++] = AGL_NO_RECOVERY;
		}
		attributes[count] = AGL_NONE;
		format = p_aglChoosePixelFormat(NULL, 0, attributes);
		if (!format)
			continue;
		p_aglDescribePixelFormat(format, AGL_DEPTH_SIZE, &found_depth);
		p_aglDescribePixelFormat(format, AGL_STENCIL_SIZE, &found_stencil);
		platform_log("OpenGL: pixel format %d: depth %d, stencil %d", attempt + 1, found_depth, found_stencil);
	}
	the_context = format ? p_aglCreateContext(format, NULL) : NULL;
	if (format)
		p_aglDestroyPixelFormat(format);
	if (!the_context)
	{
		SDL_SetError("no OpenGL context (AGL error %d)", p_aglGetError());
		return NULL;
	}
	if (!p_aglSetDrawable(the_context, (CGrafPtr)window->handle) || !p_aglSetCurrentContext(the_context))
	{
		SDL_SetError("OpenGL cannot draw into the window (AGL error %d)", p_aglGetError());
		p_aglDestroyContext(the_context);
		the_context = NULL;
	}
	if (the_context)
		memory_find(window);
	return (SDL_GLContext)the_context;
}

bool SDL_GL_MakeCurrent(SDL_Window *window, SDL_GLContext context)
{
	(void)window;
	return p_aglSetCurrentContext((agl_context)context) ? true :
		SDL_SetError("cannot make the OpenGL context current");
}

SDL_FunctionPointer SDL_GL_GetProcAddress(const char *name)
{
	return opengl_loaded ? (SDL_FunctionPointer)opengl_symbol(name) : NULL;
}

bool SDL_GL_SwapWindow(SDL_Window *window)
{
	if (!window || !the_context)
		return SDL_SetError("cannot swap");
	if (in_front || !(window->flags & SDL_WINDOW_FULLSCREEN))
		p_aglSwapBuffers(the_context);
	return true;
}

bool SDL_GL_SetSwapInterval(int interval)
{
	int value = interval ? 1 : 0;

	return the_context && p_aglSetInteger(the_context, AGL_SWAP_INTERVAL, &value) ? true :
		SDL_SetError("cannot set the swap interval");
}

/* ---------- the clipboard */

char *SDL_GetClipboardText(void)
{
	Handle text = NewHandle(0);
	long offset;
	long length = text ? GetScrap(text, 'TEXT', &offset) : 0;
	char *result = calloc(1, (size_t)(length > 0 ? length : 0) + 1);

	if (result && length > 0)
		memcpy(result, *text, (size_t)length);
	if (text)
		DisposeHandle(text);
	return result;
}

bool SDL_SetClipboardText(const char *text)
{
	ZeroScrap();
	return PutScrap((long)strlen(text), 'TEXT', (Ptr)text) == noErr ? true : SDL_SetError("cannot copy");
}

/* ---------- message boxes */

/* a dialog of the Dialog Manager's, its list of items made here: the message
and up to three buttons */

enum
{
	ALERT_WIDTH = 420,
	ALERT_BUTTON_WIDTH = 100,
	ALERT_BUTTON_HEIGHT = 20,
	ALERT_ITEM_BUTTON = 4,
	/* (text that is no field, and takes no clicks) */
	ALERT_ITEM_TEXT = 8 | 128,
};

/* adds an item (its place, its kind, its text) and gives the list's new end */
static unsigned char *alert_item(unsigned char *end, short left, short top, short right, short bottom, int kind,
	const unsigned char *text)
{
	Rect place;

	SetRect(&place, left, top, right, bottom);
	memset(end, 0, 4);
	memcpy(end + 4, &place, 8);
	end[12] = (unsigned char)kind;
	end[13] = text[0];
	memcpy(end + 14, text + 1, text[0]);
	end += 14 + text[0];
	if (text[0] & 1)
		*end++ = 0;
	return end;
}

static void pascal_text(Str255 result, const char *text)
{
	size_t length = strlen(text), index;

	result[0] = (unsigned char)(length < 255 ? length : 255);
	for (index = 0; index < result[0]; index++)
		result[index + 1] = text[index] == '\n' ? '\r' : (unsigned char)text[index];
}

bool SDL_ShowMessageBox(const SDL_MessageBoxData *data, int *button)
{
	const SDL_DisplayMode *mode = screen_mode_read();
	int index, order[3], count = data->numbuttons < 3 ? data->numbuttons : 3;
	bool shown = cursor_shown;
	Str255 text;
	size_t length = strlen(data->message);
	short lines = 1, column = 0, height, hit = 0;
	unsigned char *end;
	Handle items;
	Rect bounds;
	DialogPtr dialog;
	GrafPtr port;

	if (count < 1)
		return SDL_SetError("a message without a button");
	/* the button that Return presses is the first item */
	for (index = 0; index < count; index++)
		order[index] = index;
	for (index = 1; index < count; index++)
	{
		if (data->buttons[index].flags & SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT)
		{
			order[index] = 0;
			order[0] = index;
		}
	}
	/* (some 60 characters a line of the system's 12 points) */
	for (index = 0; index < (int)length; index++)
	{
		if (data->message[index] == '\n' || ++column > 52)
		{
			lines++;
			column = 0;
		}
	}
	height = (short)(lines * 16 + 72);
	if (height > mode->h - 60)
		height = (short)(mode->h - 60);
	items = NewHandle(2 + 8 * (14 + 256));
	if (!items)
		return SDL_SetError("no memory for a message");
	HLock(items);
	end = (unsigned char *)*items + 2;
	for (index = 0; index < count; index++)
	{
		short right = (short)(ALERT_WIDTH - 16 - index * (ALERT_BUTTON_WIDTH + 12));

		pascal_text(text, data->buttons[order[index]].text);
		end = alert_item(end, (short)(right - ALERT_BUTTON_WIDTH), (short)(height - 16 - ALERT_BUTTON_HEIGHT), right,
			(short)(height - 16), ALERT_ITEM_BUTTON, text);
	}
	/* (an item's text has 255 characters at the most: the message in pieces,
	each to its end of a line) */
	{
		const char *from = data->message;
		short top = 16, texts = 0;

		while (*from && texts < 5)
		{
			char piece[256];
			size_t size = strlen(from);
			short rows = 1;

			if (size > 255)
			{
				const char *cut = from + 255;

				while (cut > from && *cut != '\n')
					cut--;
				if (cut == from)
					for (cut = from + 255; cut > from && *cut != ' '; cut--)
						;
				size = cut > from ? (size_t)(cut - from) : 255;
			}
			memcpy(piece, from, size);
			piece[size] = 0;
			for (index = 0, column = 0; index < (int)size; index++)
			{
				if (piece[index] == '\n' || ++column > 52)
				{
					rows++;
					column = 0;
				}
			}
			pascal_text(text, piece);
			end = alert_item(end, 16, top, ALERT_WIDTH - 16, (short)(top + rows * 16), ALERT_ITEM_TEXT, text);
			top = (short)(top + rows * 16);
			from += size;
			if (*from == '\n' || *from == ' ')
				from++;
			texts++;
		}
		**(short **)items = (short)(count + texts - 1);
	}
	HUnlock(items);
	SetHandleSize(items, (Size)(end - (unsigned char *)*items));
	SetRect(&bounds, (short)((mode->w - ALERT_WIDTH) / 2), (short)((mode->h - height) / 3),
		(short)((mode->w + ALERT_WIDTH) / 2), (short)((mode->h - height) / 3 + height));
	GetPort(&port);
	pascal_text(text, data->title);
	/* (it disposes of the items' list with itself) */
	dialog = NewDialog(NULL, &bounds, text, true, dBoxProc, (WindowPtr)-1L, false, 0, items);
	if (!dialog)
	{
		DisposeHandle(items);
		return SDL_SetError("cannot show a message");
	}
	cursor_apply(true);
	InitCursor();
	/* the ring around the button that Return presses */
	SetPort((GrafPtr)dialog);
	DrawDialog(dialog);
	{
		Rect ring;

		SetRect(&ring, ALERT_WIDTH - 16 - ALERT_BUTTON_WIDTH - 4, (short)(height - 16 - ALERT_BUTTON_HEIGHT - 4),
			ALERT_WIDTH - 16 + 4, (short)(height - 16 + 4));
		PenSize(3, 3);
		FrameRoundRect(&ring, 16, 16);
		PenNormal();
	}
	SysBeep(1);
	do
		ModalDialog(NULL, &hit);
	while (hit < 1 || hit > count);
	DisposeDialog(dialog);
	SetPort(port);
	cursor_apply(shown && (!the_window || !the_window->relative));
	if (button)
		*button = data->buttons[order[hit - 1]].buttonID;
	return true;
}

bool SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags flags, const char *title, const char *message, SDL_Window *window)
{
	static const SDL_MessageBoxButtonData ok = { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "OK" };
	SDL_MessageBoxData data;

	memset(&data, 0, sizeof(data));
	data.flags = flags;
	data.window = window;
	data.title = title;
	data.message = message;
	data.numbuttons = 1;
	data.buttons = &ok;
	return SDL_ShowMessageBox(&data, NULL);
}

bool SDL_OpenURL(const char *url)
{
	(void)url;
	return SDL_SetError("no browser to open");
}

void SDL_ShowOpenFileDialog(SDL_DialogFileCallback callback, void *userdata, SDL_Window *window,
	const SDL_DialogFileFilter *filters, int filter_count, const char *location, bool many)
{
	(void)window;
	(void)filters;
	(void)filter_count;
	(void)location;
	(void)many;
	SDL_SetError("no file dialog");
	callback(userdata, NULL, -1);
}

/* ---------- sound: the Sound Manager's, 16-bit, fed from a thread */

enum
{
	/* (512 frames each: some 370 ms at 44.1 kHz in all, of which as many are
	filled ahead as the time between two turns of the thread asks for. It has
	its turn when the game gives it, once a frame at the least) */
	AUDIO_BUFFER_COUNT = 32,
	AUDIO_BUFFER_FRAMES = 512,
	AUDIO_LEAST_AHEAD = 6,
	AUDIO_MAXIMUM_CHANNELS = 8,
	SAMPLED_SYNTHESIZER = 5,
	INITIALIZE_STEREO = 0x00C0,
};

struct SDL_AudioStream
{
	SDL_AudioSpec spec;
	SDL_AudioStreamCallback callback;
	void *userdata;
	SndChannelPtr channel;
	pthread_t thread;
	bool started, stopping;
	ExtSoundHeader headers[AUDIO_BUFFER_COUNT];
	short samples[AUDIO_BUFFER_COUNT][AUDIO_BUFFER_FRAMES * 2];
	/* buffers given to the channel, and those it has played: the second is
	counted in its interrupt */
	unsigned long queued;
	volatile unsigned long played;
	/* the frames the callback put, which one buffer takes */
	float *pending;
	int pending_frames, pending_capacity;
};

static const SDL_AudioDeviceID audio_playback_device = 2;

SDL_AudioDeviceID *SDL_GetAudioPlaybackDevices(int *count)
{
	SDL_AudioDeviceID *devices = calloc(2, sizeof(*devices));

	if (devices)
		devices[0] = audio_playback_device;
	if (count)
		*count = devices ? 1 : 0;
	return devices;
}

SDL_AudioDeviceID *SDL_GetAudioRecordingDevices(int *count)
{
	if (count)
		*count = 0;
	return calloc(1, sizeof(SDL_AudioDeviceID));
}

const char *SDL_GetAudioDeviceName(SDL_AudioDeviceID device)
{
	(void)device;
	return "Sound Manager";
}

bool SDL_GetAudioDeviceFormat(SDL_AudioDeviceID device, SDL_AudioSpec *spec, int *frames)
{
	if (device == SDL_AUDIO_DEVICE_DEFAULT_RECORDING)
		return SDL_SetError("no recording");
	spec->format = SDL_AUDIO_S16;
	spec->channels = 2;
	spec->freq = 44100;
	if (frames)
		*frames = AUDIO_BUFFER_FRAMES;
	return true;
}

/* (in an interrupt: it only counts) */
static pascal void audio_played(SndChannel *channel, SndCommand *command)
{
	(void)command;
	((SDL_AudioStream *)channel->userInfo)->played++;
}

static short audio_sample(float value)
{
	return (short)(value > 1.0f ? 32767 : value < -1.0f ? -32768 : value * 32767.0f);
}

/* a buffer from the callback's frames, the channels past the first two mixed
into them (centre, the low frequencies and the rest, quieter) */
static void audio_fill(SDL_AudioStream *stream, short *output)
{
	int channels = stream->spec.channels;
	int frame, channel, taken;

	if (stream->pending_frames < AUDIO_BUFFER_FRAMES)
	{
		int bytes = (AUDIO_BUFFER_FRAMES - stream->pending_frames) * channels * (int)sizeof(float);

		stream->callback(stream->userdata, stream, bytes, bytes);
	}
	taken = stream->pending_frames < AUDIO_BUFFER_FRAMES ? stream->pending_frames : AUDIO_BUFFER_FRAMES;
	for (frame = 0; frame < taken; frame++)
	{
		const float *input = stream->pending + frame * channels;
		float left = input[0], right = channels > 1 ? input[1] : input[0];

		for (channel = 2; channel < channels; channel++)
		{
			left += input[channel] * 0.5f;
			right += input[channel] * 0.5f;
		}
		*output++ = audio_sample(left);
		*output++ = audio_sample(right);
	}
	memset(output, 0, (size_t)(AUDIO_BUFFER_FRAMES - taken) * 2 * sizeof(short));
	stream->pending_frames -= taken;
	if (taken)
		memmove(stream->pending, stream->pending + taken * channels,
			(size_t)stream->pending_frames * channels * sizeof(float));
}

/* how many buffers to have ahead: enough for half as long again as the longest
wait for a turn of late, so that a slow scene does not break the sound up and
a fast one is heard when it is seen */
static unsigned long audio_ahead(const SDL_AudioStream *stream)
{
	static Uint64 last, longest;
	Uint64 now = SDL_GetTicksNS(), wait = last ? now - last : 0;
	unsigned long wanted;

	last = now;
	/* (forgotten over some seconds: 50 ms of it in one) */
	longest = longest > wait / 20 ? longest - wait / 20 : 0;
	if (wait > longest)
		longest = wait;
	wanted = AUDIO_LEAST_AHEAD + (unsigned long)(longest * 3 / 2 * stream->spec.freq / 1000000000ULL / AUDIO_BUFFER_FRAMES);
	return wanted < AUDIO_BUFFER_COUNT ? wanted : AUDIO_BUFFER_COUNT;
}

static void *audio_thread(void *argument)
{
	SDL_AudioStream *stream = argument;

	while (!stream->stopping)
	{
		unsigned long ahead = audio_ahead(stream);

		while (stream->queued - stream->played < ahead)
		{
			int index = (int)(stream->queued % AUDIO_BUFFER_COUNT);
			SndCommand command;

			audio_fill(stream, stream->samples[index]);
			command.cmd = bufferCmd;
			command.param1 = 0;
			command.param2 = (long)&stream->headers[index];
			if (SndDoCommand(stream->channel, &command, true) != noErr)
				break;
			command.cmd = callBackCmd;
			command.param2 = 0;
			SndDoCommand(stream->channel, &command, true);
			stream->queued++;
		}
		SDL_Delay(5);
	}
	return NULL;
}

SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID device, const SDL_AudioSpec *spec,
	SDL_AudioStreamCallback callback, void *userdata)
{
	SDL_AudioStream *stream;
	OSErr error;
	int index;

	if (device == SDL_AUDIO_DEVICE_DEFAULT_RECORDING || (device != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK &&
		device != audio_playback_device))
	{
		SDL_SetError("no recording");
		return NULL;
	}
	if (!spec || !callback || spec->format != SDL_AUDIO_F32 || spec->channels < 1 ||
		spec->channels > AUDIO_MAXIMUM_CHANNELS)
	{
		SDL_SetError("unsupported audio format");
		return NULL;
	}
	stream = calloc(1, sizeof(*stream));
	if (!stream)
	{
		SDL_SetError("out of memory");
		return NULL;
	}
	stream->spec = *spec;
	stream->callback = callback;
	stream->userdata = userdata;
	error = SndNewChannel(&stream->channel, SAMPLED_SYNTHESIZER, INITIALIZE_STEREO, NewSndCallbackProc(audio_played));
	if (error != noErr)
	{
		free(stream);
		SDL_SetError("cannot open a sound channel (error %d)", error);
		return NULL;
	}
	stream->channel->userInfo = (long)stream;
	the_channel = stream->channel;
	for (index = 0; index < AUDIO_BUFFER_COUNT; index++)
	{
		ExtSoundHeader *header = &stream->headers[index];

		header->samplePtr = (Ptr)stream->samples[index];
		header->numChannels = 2;
		/* (a whole number of hertz in the high half) */
		header->sampleRate = (Fixed)((unsigned long)spec->freq << 16);
		header->encode = extSH;
		header->baseFrequency = 60;
		header->numFrames = AUDIO_BUFFER_FRAMES;
		header->sampleSize = 16;
	}
	return stream;
}

bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *stream)
{
	if (!stream)
		return SDL_SetError("no stream");
	if (!stream->started)
		stream->started = pthread_create(&stream->thread, NULL, audio_thread, stream) == 0;
	return stream->started ? true : SDL_SetError("cannot start the sound's thread");
}

bool SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *data, int length)
{
	int frames, channels;

	if (!stream || length < 0)
		return SDL_SetError("no stream");
	channels = stream->spec.channels;
	frames = length / (int)(channels * sizeof(float));
	if (stream->pending_frames + frames > stream->pending_capacity)
	{
		int capacity = (stream->pending_frames + frames) * 2;
		float *pending = realloc(stream->pending, (size_t)capacity * channels * sizeof(float));

		if (!pending)
			return SDL_SetError("out of memory");
		stream->pending = pending;
		stream->pending_capacity = capacity;
	}
	memcpy(stream->pending + stream->pending_frames * channels, data, (size_t)frames * channels * sizeof(float));
	stream->pending_frames += frames;
	return true;
}

/* (recording's: there is none) */
int SDL_GetAudioStreamAvailable(SDL_AudioStream *stream)
{
	(void)stream;
	return 0;
}

int SDL_GetAudioStreamData(SDL_AudioStream *stream, void *buffer, int length)
{
	(void)stream;
	(void)buffer;
	(void)length;
	return -1;
}

static void sound_close(void)
{
	if (the_channel)
		SndDisposeChannel(the_channel, true);
	the_channel = NULL;
}

void SDL_DestroyAudioStream(SDL_AudioStream *stream)
{
	if (!stream)
		return;
	stream->stopping = true;
	if (stream->started)
		pthread_join(stream->thread, NULL);
	if (the_channel == stream->channel)
		sound_close();
	free(stream->pending);
	free(stream);
}

/* ---------- virtual joysticks: none (gamepads: macos9_pads.c) */

SDL_JoystickID SDL_AttachVirtualJoystick(const SDL_VirtualJoystickDesc *description)
{
	(void)description;
	SDL_SetError("no virtual joysticks");
	return 0;
}

SDL_Joystick *SDL_OpenJoystick(SDL_JoystickID identifier)
{
	(void)identifier;
	SDL_SetError("no joysticks");
	return NULL;
}

bool SDL_SetJoystickVirtualAxis(SDL_Joystick *joystick, int axis, Sint16 value)
{
	(void)joystick;
	(void)axis;
	(void)value;
	return SDL_SetError("no joysticks");
}

bool SDL_SetJoystickVirtualButton(SDL_Joystick *joystick, int button, bool down)
{
	(void)joystick;
	(void)button;
	(void)down;
	return SDL_SetError("no joysticks");
}

/* ---------- the 2D renderer: none (the updater's window goes without) */

SDL_Renderer *SDL_CreateRenderer(SDL_Window *window, const char *name)
{
	(void)window;
	(void)name;
	SDL_SetError("no 2D renderer");
	return NULL;
}

void SDL_DestroyRenderer(SDL_Renderer *renderer)
{
	(void)renderer;
}

bool SDL_SetRenderDrawColor(SDL_Renderer *renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
	(void)renderer;
	(void)r;
	(void)g;
	(void)b;
	(void)a;
	return SDL_SetError("no 2D renderer");
}

bool SDL_SetRenderScale(SDL_Renderer *renderer, float x, float y)
{
	(void)renderer;
	(void)x;
	(void)y;
	return SDL_SetError("no 2D renderer");
}

bool SDL_SetRenderVSync(SDL_Renderer *renderer, int vsync)
{
	(void)renderer;
	(void)vsync;
	return SDL_SetError("no 2D renderer");
}

bool SDL_RenderClear(SDL_Renderer *renderer)
{
	(void)renderer;
	return SDL_SetError("no 2D renderer");
}

bool SDL_RenderFillRect(SDL_Renderer *renderer, const SDL_FRect *rectangle)
{
	(void)renderer;
	(void)rectangle;
	return SDL_SetError("no 2D renderer");
}

bool SDL_RenderDebugText(SDL_Renderer *renderer, float x, float y, const char *text)
{
	(void)renderer;
	(void)x;
	(void)y;
	(void)text;
	return SDL_SetError("no 2D renderer");
}

bool SDL_RenderPresent(SDL_Renderer *renderer)
{
	(void)renderer;
	return SDL_SetError("no 2D renderer");
}
