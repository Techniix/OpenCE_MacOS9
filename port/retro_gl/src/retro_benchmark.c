/*
RETRO_BENCHMARK.C

What a tester's machine can tell without its tester: the benchmark. It measures
the processor, the memory, the disk and the graphics card alone, asks the card
to draw what the renderer relies on, then plays the same moments of the levels
that are installed and writes how long each frame took and what for. All of it
goes in one text file, "Halo Report.txt" beside the game, with a small picture
of each scene (port/macos9/tools/read_report.py reads it).

HALO_BENCHMARK=1 begins it; on the Mac, the document "Halo Benchmark" does
(port/macos9/src/benchmark.c). The game runs one tick a frame then
(debug.fixed_step), so that every machine draws the same frames, however slow
it is; the reader works out from a tick's time and a picture's how fast the
game would play.

The report is closed after every step. Begun again after a step that stopped
the machine, the benchmark goes on in the same file after that step.
*/

#include "retro_internal.h"

#ifdef HALO_BENCHMARK

#include "port_config.h"
#include "profile_sections.h"
#include "sdl_platform.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define REPORT_FORMAT 1

enum
{
	MAXIMUM_STEPS = 32,
	/* a scene: at the most this many frames measured, or this long */
	MEASURED_FRAMES = 240,
	MEASURED_SECONDS = 25,
	/* frames after a change, before measuring: textures are sent then */
	SETTLE_FRAMES = 12,
	/* of the ticks before a scene, one in so many is drawn */
	FORWARD_DRAWN = 15,
	FORWARD_SECONDS = 120,
	LOAD_SECONDS = 400,

	PICTURE_WIDTH = 320,
	PICTURE_HEIGHT = 240,

	GRID_WIDTH = 40,
	GRID_HEIGHT = 25,
	CHECK_TOLERANCE = 14,
};

/* ---------- the game's (compiled apart from this layer) */

unsigned char hs_compile_and_evaluate(const char *expression);
unsigned char game_in_progress(void);
unsigned char main_menu_is_loaded(void);
const char *cache_file_loaded_map_name(void);
long game_time_get(void);
extern unsigned char debug_no_drawing;
extern void (*halo_frame_hook)(void);
/* (the game's own zlib) */
int compress2(unsigned char *to, unsigned long *to_size, const unsigned char *from, unsigned long from_size, int level);

/* dsound_sdl.c's */
extern Uint64 dsound_sdl_mix_time;

/* ---------- the machine's (port/macos9/src/benchmark.c) */

typedef void (*report_line)(const char *format, ...);
#ifdef macintosh
/* its processor, memory, system and extensions */
void macos9_benchmark_machine(report_line line);
/* what is written is on the disk */
void macos9_benchmark_settle(void);
/* the end, told to who waits */
void macos9_benchmark_done(int complete);
const char *macos9_version(void);
#endif

/* ---------- the report */

static char report_path[512];
static FILE *report;
/* the step last begun in the file that is there */
static int resume_after = -1;
static int complete;

static const char *line_end =
#ifdef macintosh
	/* (SimpleText's) */
	"\r";
#else
	"\n";
#endif

static void write_text(const char *text)
{
	if (!report)
		report = fopen(report_path, "ab");
	if (!report)
		return;
	fputs(text, report);
	fputs(line_end, report);
}

static void line(const char *format, ...)
{
	char text[1024];
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(text, sizeof(text), format, arguments);
	va_end(arguments);
	write_text(text);
}

/* closed: what follows may stop the machine */
static void settle(void)
{
	if (report)
		fclose(report);
	report = NULL;
#ifdef macintosh
	macos9_benchmark_settle();
#endif
}

/* the game's log, in the report as it is written (macos9_log_write) */
void retro_benchmark_log(const char *bytes, unsigned long size)
{
	static char held[400];
	static unsigned long length;

	if (!benchmark_running || !report_path[0] || complete)
		return;
	while (size--)
	{
		char character = *bytes++;

		if (character == '\n' || character == '\r' || length == sizeof(held) - 1)
		{
			held[length] = 0;
			/* (what each pixel shader is, is the same everywhere; and the
			machine's address on its network is nobody's business) */
			if (length && !strstr(held, "pixel shader ") && !strstr(held, "network: "))
				line("| %s", strncmp(held, "halo-linux: ", 12) ? held : held + 12);
			length = 0;
		}
		if (character != '\n' && character != '\r')
			held[length++] = character;
	}
}

/* the player stops it: not the machine's fault, so the next one begins anew */
void retro_benchmark_quit(void)
{
	if (!benchmark_running || complete)
		return;
	line("== stopped by the player");
	complete = 1;
	settle();
}

static const char *version(void)
{
#ifdef macintosh
	return macos9_version();
#else
	return "local";
#endif
}

/* the file as it was left: gone on with after a step that never ended, if the
same version wrote it */
static void report_begin(void)
{
	char text[256], found[64] = "";
	FILE *file;
	int last = -1, ended = 0;

	snprintf(report_path, sizeof(report_path), "%s/Halo Report.txt", platform_data_root());
	file = fopen(report_path, "rb");
	if (file)
	{
		size_t used = 0;
		int character;

		while ((character = fgetc(file)) != EOF)
		{
			if (character != '\r' && character != '\n')
			{
				if (used < sizeof(text) - 1)
					text[used++] = (char)character;
				continue;
			}
			text[used] = 0;
			used = 0;
			if (!strncmp(text, "version ", 8))
				snprintf(found, sizeof(found), "%.63s", text + 8);
			else if (!strncmp(text, "== step ", 8))
				last = atoi(text + 8);
			else if (!strncmp(text, "== end", 6) || !strncmp(text, "== stopped by", 13))
				ended = 1;
		}
		fclose(file);
	}
	if (last >= 0 && !ended && !strcmp(found, version()))
	{
		resume_after = last;
		line("");
		line("== begun again: the last time ended in step %d", last);
	}
	else
	{
		remove(report_path);
		line("OpenCE Halo benchmark report");
		line("format %d", REPORT_FORMAT);
		line("version %s", version());
	}
	settle();
}

/* ---------- sections (profile_sections.h) */

BOOL benchmark_running;
int benchmark_measuring;
static struct benchmark_section *sections;

void benchmark_section_enter(struct benchmark_section *section)
{
	if (!section->listed)
	{
		section->listed = 1;
		section->next = sections;
		sections = section;
	}
	section->started = SDL_GetTicksNS();
}

void benchmark_section_exit(struct benchmark_section *section)
{
	section->time += SDL_GetTicksNS() - section->started;
	section->count++;
	section->started = 0;
}

static void sections_clear(void)
{
	struct benchmark_section *section;

	for (section = sections; section; section = section->next)
	{
		section->time = section->started = 0;
		section->count = 0;
	}
}

/* ---------- the processor, the memory and the disk */

static volatile unsigned long sink;
static volatile float float_sink;

static double seconds_since(Uint64 started)
{
	return (double)(SDL_GetTicksNS() - started) / 1e9;
}

static double integer_test(unsigned long rounds)
{
	unsigned long state = 1, index;
	Uint64 started = SDL_GetTicksNS();

	for (index = 0; index < rounds; index++)
	{
		state ^= state << 13;
		state ^= state >> 17;
		state += index;
	}
	sink = state;
	return rounds / seconds_since(started) / 1e6;
}

/* a vertex by a matrix of 16, as the renderer's work is */
static double transform_test(unsigned long rounds)
{
	static float from[512][4], to[512][4];
	static float matrix[4][4] = { { 1, .1f, .2f, 3 }, { .1f, 1, .3f, 2 }, { .2f, .3f, 1, 1 }, { 0, 0, .5f, 1 } };
	unsigned long round;
	int index, row;
	Uint64 started;

	for (index = 0; index < 512; index++)
	{
		from[index][0] = (float)index;
		from[index][1] = (float)(index & 15);
		from[index][2] = (float)(index & 31);
		from[index][3] = 1.0f;
	}
	started = SDL_GetTicksNS();
	for (round = 0; round < rounds; round++)
	{
		for (index = 0; index < 512; index++)
		{
			const float *a = from[index];

			for (row = 0; row < 4; row++)
				to[index][row] = a[0] * matrix[row][0] + a[1] * matrix[row][1] + a[2] * matrix[row][2] + a[3] * matrix[row][3];
		}
		float_sink = to[round & 511][round & 3];
	}
	return rounds * 512 / seconds_since(started) / 1e6;
}

static double divide_test(unsigned long rounds)
{
	float value = 1.0f;
	unsigned long index;
	Uint64 started = SDL_GetTicksNS();

	for (index = 0; index < rounds; index++)
		value = 3.0f / (value + 1.25f);
	float_sink = value;
	return rounds / seconds_since(started) / 1e6;
}

/* megabytes a second, and none when there is no memory for it */
static double copy_test(unsigned long size, int reading)
{
	unsigned long *from = malloc(size), *to = malloc(size), rounds = 0, index, sum = 0;
	double seconds = 0.0;

	if (from && to)
	{
		Uint64 started;

		memset(from, 1, size);
		memset(to, 2, size);
		started = SDL_GetTicksNS();
		do
		{
			if (reading)
				for (index = 0; index < size / sizeof(*from); index += 8)
					sum += from[index];
			else
				memcpy(to, from, size);
			sink = sum + to[rounds % (size / sizeof(*to))];
			rounds++;
			seconds = seconds_since(started);
		}
		while (seconds < 0.15);
	}
	free(from);
	free(to);
	return seconds > 0.0 ? rounds * (size / 1048576.0) / seconds : 0.0;
}

static FILE *map_open(const char *name)
{
	char path[600];

	snprintf(path, sizeof(path), "%s/maps/%s.map", platform_data_root(), name);
	return fopen(path, "rb");
}

static void disk_test(const char *name)
{
	enum { PIECE = 65536, PIECES = 96, SEEKS = 24 };
	FILE *file = map_open(name);
	void *piece = malloc(PIECE);
	unsigned long read = 0, index;
	Uint64 started;
	double seconds;
	long size;

	if (file && piece)
	{
		setvbuf(file, NULL, _IONBF, 0);
		fseek(file, 0, SEEK_END);
		size = ftell(file);
		/* (from its middle: its start may still be in the system's cache) */
		fseek(file, size / 2 & ~2047L, SEEK_SET);
		started = SDL_GetTicksNS();
		for (index = 0; index < PIECES; index++)
			read += (unsigned long)fread(piece, 1, PIECE, file);
		seconds = seconds_since(started);
		line("disk_read_mb_per_s %.2f", read / 1048576.0 / seconds);
		started = SDL_GetTicksNS();
		for (index = 0; index < SEEKS; index++)
		{
			fseek(file, (long)((double)size * ((index * 37 + 11) % 97) / 98.0) & ~2047L, SEEK_SET);
			read += (unsigned long)fread(piece, 1, 16384, file);
		}
		line("disk_seek_ms %.1f", seconds_since(started) * 1000.0 / SEEKS);
	}
	if (file)
		fclose(file);
	free(piece);
}

static const char *const map_names[] = { "ui", "a10", "a30", "a50", "b30", "b40", "c10", "c20", "c40", "d20", "d40",
	"beavercreek", "bloodgulch", "boardingaction", "carousel", "chillout", "damnation", "hangemhigh", "longest",
	"prisoner", "putput", "ratrace", "sidewinder", "wizard", NULL };

static void step_machine(void)
{
	char maps[400] = "";
	Uint64 started;
	int index;

#ifdef macintosh
	macos9_benchmark_machine(line);
#endif
	for (index = 0; map_names[index]; index++)
	{
		FILE *file = map_open(map_names[index]);

		if (!file)
			continue;
		fclose(file);
		snprintf(maps + strlen(maps), sizeof(maps) - strlen(maps), " %s", map_names[index]);
	}
	line("maps%s", maps);
	started = SDL_GetTicksNS();
	for (index = 0; index < 1000; index++)
		SDL_GetTicksNS();
	line("clock_read_us %.2f", seconds_since(started) * 1000.0);
	line("integer_mops %.1f", integer_test(6000000));
	line("transform_mvertices %.2f", transform_test(3000));
	line("divide_mops %.1f", divide_test(2000000));
	line("copy_16k_mb_per_s %.0f", copy_test(16384, 0));
	line("copy_200k_mb_per_s %.0f", copy_test(200 * 1024, 0));
	line("copy_700k_mb_per_s %.0f", copy_test(700 * 1024, 0));
	line("copy_4m_mb_per_s %.0f", copy_test(4 * 1048576, 0));
	line("read_4m_mlines_per_s %.2f", copy_test(4 * 1048576, 1) / 32.0);
	disk_test("ui");
}

/* ---------- the card */

/* what the renderer has no use for */
static struct
{
	void (RETRO_GL_API *PushAttrib)(RGLbitfield mask);
	void (RETRO_GL_API *PopAttrib)(void);
	void (RETRO_GL_API *PushClientAttrib)(RGLbitfield mask);
	void (RETRO_GL_API *PopClientAttrib)(void);
	void (RETRO_GL_API *ReadPixels)(RGLint x, RGLint y, RGLsizei width, RGLsizei height, RGLenum format, RGLenum type,
		RGLvoid *pixels);
} gl;

static BOOL gl_find(void)
{
	*(SDL_FunctionPointer *)&gl.PushAttrib = SDL_GL_GetProcAddress("glPushAttrib");
	*(SDL_FunctionPointer *)&gl.PopAttrib = SDL_GL_GetProcAddress("glPopAttrib");
	*(SDL_FunctionPointer *)&gl.PushClientAttrib = SDL_GL_GetProcAddress("glPushClientAttrib");
	*(SDL_FunctionPointer *)&gl.PopClientAttrib = SDL_GL_GetProcAddress("glPopClientAttrib");
	*(SDL_FunctionPointer *)&gl.ReadPixels = SDL_GL_GetProcAddress("glReadPixels");
	return gl.PushAttrib && gl.PopAttrib && gl.PushClientAttrib && gl.PopClientAttrib && gl.ReadPixels;
}

struct card_vertex
{
	float position[4];
	unsigned char color[4];
	float texture[2][2];
	/* (as large as the renderer's) */
	float rest[10];
};

static struct card_vertex vertices[GRID_WIDTH * GRID_HEIGHT];
static unsigned short grid[(GRID_WIDTH - 1) * (GRID_HEIGHT - 1) * 6];
static RGLuint card_textures[2];

/* all is drawn: a pixel read back, as some drivers' glFinish does not wait */
static void card_wait(void)
{
	unsigned char pixel[4];

	RGL.rgl_glFinish();
	gl.ReadPixels(retro_device_area()[0], retro_device_area()[1], 1, 1, RGL_RGBA, RGL_UNSIGNED_BYTE, pixel);
}

static void unit_select(int unit)
{
	if (RGL.rgl_glActiveTextureARB)
	{
		RGL.rgl_glActiveTextureARB(RGL_TEXTURE0 + unit);
		RGL.rgl_glClientActiveTextureARB(RGL_TEXTURE0 + unit);
	}
}

static int units(void)
{
	return retro_gl_capabilities.texture_units > 1 ? 2 : 1;
}

/* the state all of the tests begin with */
static void card_plain(void)
{
	static const RGLenum off[] = { RGL_DEPTH_TEST, RGL_BLEND, RGL_ALPHA_TEST, RGL_STENCIL_TEST, RGL_CULL_FACE, RGL_FOG,
		RGL_SCISSOR_TEST, RGL_POLYGON_OFFSET_FILL, RGL_LIGHTING };
	int index, unit;

	for (index = 0; index < (int)(sizeof(off) / sizeof(off[0])); index++)
		RGL.rgl_glDisable(off[index]);
	RGL.rgl_glColorMask(RGL_TRUE, RGL_TRUE, RGL_TRUE, RGL_TRUE);
	RGL.rgl_glDepthMask(RGL_TRUE);
	RGL.rgl_glDepthRange(0.0, 1.0);
	RGL.rgl_glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	RGL.rgl_glEnableClientState(RGL_VERTEX_ARRAY);
	RGL.rgl_glEnableClientState(RGL_COLOR_ARRAY);
	RGL.rgl_glVertexPointer(4, RGL_FLOAT, sizeof(vertices[0]), vertices[0].position);
	RGL.rgl_glColorPointer(4, RGL_UNSIGNED_BYTE, sizeof(vertices[0]), vertices[0].color);
	for (unit = retro_gl_capabilities.texture_units - 1; unit >= 0; unit--)
	{
		unit_select(unit);
		RGL.rgl_glDisable(RGL_TEXTURE_2D);
		RGL.rgl_glDisableClientState(RGL_TEXTURE_COORD_ARRAY);
		if (unit < 2)
			RGL.rgl_glTexCoordPointer(2, RGL_FLOAT, sizeof(vertices[0]), vertices[0].texture[unit]);
	}
}

static void unit_begin(int unit, RGLenum mode)
{
	unit_select(unit);
	RGL.rgl_glEnable(RGL_TEXTURE_2D);
	RGL.rgl_glEnableClientState(RGL_TEXTURE_COORD_ARRAY);
	RGL.rgl_glBindTexture(RGL_TEXTURE_2D, card_textures[unit]);
	RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_MIN_FILTER, RGL_LINEAR);
	RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_MAG_FILTER, RGL_LINEAR);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_TEXTURE_ENV_MODE, (RGLint)mode);
}

/* a square over the part of the window that is this much of it each way */
static void square(float size, float z, int red, int green, int blue, int alpha)
{
	int index;

	for (index = 0; index < 4; index++)
	{
		struct card_vertex *vertex = &vertices[index];
		int right = index == 1 || index == 2, top = index > 1;

		vertex->position[0] = right ? size : -size;
		vertex->position[1] = top ? size : -size;
		vertex->position[2] = z;
		vertex->position[3] = 1.0f;
		vertex->color[0] = (unsigned char)red;
		vertex->color[1] = (unsigned char)green;
		vertex->color[2] = (unsigned char)blue;
		vertex->color[3] = (unsigned char)alpha;
		vertex->texture[0][0] = vertex->texture[1][0] = right ? 2.5f : 0.0f;
		vertex->texture[0][1] = vertex->texture[1][1] = top ? 1.875f : 0.0f;
	}
}

static void square_draw(void)
{
	static const unsigned short corners[6] = { 0, 1, 2, 0, 2, 3 };

	RGL.rgl_glDrawElements(RGL_TRIANGLES, 6, RGL_UNSIGNED_SHORT, corners);
}

/* the window filled again and again, in million pixels a second */
static double fill_test(void)
{
	const int *area = retro_device_area();
	unsigned long count = 4, index;
	double seconds;

	for (;;)
	{
		Uint64 started;

		card_wait();
		started = SDL_GetTicksNS();
		for (index = 0; index < count; index++)
			square_draw();
		card_wait();
		seconds = seconds_since(started);
		if (seconds > 0.12 || count >= 1024)
			break;
		count *= seconds > 0.03 ? 4 : 8;
	}
	return (double)count * area[2] * area[3] / seconds / 1e6;
}

/* a net of 1000 vertices, small on the screen: million triangles a second */
static double vertices_test(BOOL locked)
{
	int x, y, at = 0;
	unsigned long count = 8, index;
	double seconds;

	for (y = 0; y < GRID_HEIGHT; y++)
	{
		for (x = 0; x < GRID_WIDTH; x++)
		{
			struct card_vertex *vertex = &vertices[y * GRID_WIDTH + x];

			vertex->position[0] = (float)x / GRID_WIDTH * 0.2f;
			vertex->position[1] = (float)y / GRID_HEIGHT * 0.2f;
			vertex->position[2] = 0.0f;
			vertex->position[3] = 1.0f;
			memset(vertex->color, 200, 4);
			vertex->texture[0][0] = vertex->texture[1][0] = x / 8.0f;
			vertex->texture[0][1] = vertex->texture[1][1] = y / 8.0f;
			if (x && y)
			{
				unsigned short here = (unsigned short)(y * GRID_WIDTH + x);

				grid[at++] = here;
				grid[at++] = (unsigned short)(here - 1);
				grid[at++] = (unsigned short)(here - GRID_WIDTH);
				grid[at++] = (unsigned short)(here - 1);
				grid[at++] = (unsigned short)(here - GRID_WIDTH - 1);
				grid[at++] = (unsigned short)(here - GRID_WIDTH);
			}
		}
	}
	for (;;)
	{
		Uint64 started;

		card_wait();
		started = SDL_GetTicksNS();
		for (index = 0; index < count; index++)
		{
			if (locked)
				RGL.rgl_glLockArraysEXT(0, GRID_WIDTH * GRID_HEIGHT);
			RGL.rgl_glDrawElements(RGL_TRIANGLES, at, RGL_UNSIGNED_SHORT, grid);
			if (locked)
				RGL.rgl_glUnlockArraysEXT();
		}
		card_wait();
		seconds = seconds_since(started);
		if (seconds > 0.12 || count >= 1024)
			break;
		count *= seconds > 0.03 ? 4 : 8;
	}
	return (double)count * at / 3 / seconds / 1e6;
}

/* textures of 256 by 256 sent and each drawn with once: megabytes a second */
static double upload_test(RGLint internal, RGLenum format, RGLenum type, int texel_size, const void *texels)
{
	unsigned long count = 0;
	double seconds;
	Uint64 started;

	card_wait();
	started = SDL_GetTicksNS();
	do
	{
		RGL.rgl_glTexImage2D(RGL_TEXTURE_2D, 0, internal, 256, 256, 0, format, type, texels);
		square_draw();
		card_wait();
		count++;
		seconds = seconds_since(started);
	}
	while (seconds < 0.15);
	return count * (65536.0 * texel_size / 1048576.0) / seconds;
}

static void texture_plain(int unit, int red, int green, int blue, int alpha)
{
	unsigned char texels[8 * 8 * 4];
	int index;

	for (index = 0; index < 64; index++)
	{
		texels[index * 4] = (unsigned char)red;
		texels[index * 4 + 1] = (unsigned char)green;
		texels[index * 4 + 2] = (unsigned char)blue;
		texels[index * 4 + 3] = (unsigned char)alpha;
	}
	unit_select(unit);
	RGL.rgl_glBindTexture(RGL_TEXTURE_2D, card_textures[unit]);
	RGL.rgl_glTexImage2D(RGL_TEXTURE_2D, 0, RGL_RGBA, 8, 8, 0, RGL_RGBA, RGL_UNSIGNED_BYTE, texels);
}

static void combine(int unit, RGLint function, RGLint first, RGLint second, RGLint third, RGLint scale)
{
	unit_begin(unit, RGL_COMBINE);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_COMBINE_RGB, function);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_RGB_SCALE, scale);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_SOURCE0_RGB, first);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_OPERAND0_RGB, RGL_SRC_COLOR);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_SOURCE1_RGB, second);
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_OPERAND1_RGB, RGL_SRC_COLOR);
	if (third)
	{
		RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_SOURCE2_RGB, third);
		/* (all that EXT_texture_env_combine has for the third) */
		RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, RGL_OPERAND2_RGB, RGL_SRC_ALPHA);
	}
}

/* what is in the window at a place of it (halves of its size), as wanted */
static void check(const char *name, float x, float y, int red, int green, int blue)
{
	const int *area = retro_device_area();
	unsigned char pixel[4] = { 0, 0, 0, 0 };
	BOOL passed;
	unsigned error;

	card_wait();
	gl.ReadPixels(area[0] + (int)(area[2] * (x + 1.0f) / 2.0f), area[1] + (int)(area[3] * (y + 1.0f) / 2.0f), 1, 1, RGL_RGBA,
		RGL_UNSIGNED_BYTE, pixel);
	error = RGL.rgl_glGetError();
	passed = !error && abs(pixel[0] - red) <= CHECK_TOLERANCE && abs(pixel[1] - green) <= CHECK_TOLERANCE &&
		abs(pixel[2] - blue) <= CHECK_TOLERANCE;
	line("check %s %s: %d %d %d, expected %d %d %d%s", passed ? "ok" : "BAD", name, pixel[0], pixel[1], pixel[2], red, green,
		blue, error ? " (OpenGL error)" : "");
	card_plain();
	RGL.rgl_glClear(RGL_COLOR_BUFFER_BIT | RGL_DEPTH_BUFFER_BIT);
}

static void checks(void)
{
	texture_plain(0, 100, 150, 200, 255);
	if (units() > 1)
		texture_plain(1, 200, 100, 50, 255);
	card_plain();
	RGL.rgl_glClear(RGL_COLOR_BUFFER_BIT | RGL_DEPTH_BUFFER_BIT);

	unit_begin(0, RGL_MODULATE);
	square(0.5f, 0.0f, 128, 128, 128, 255);
	square_draw();
	check("a texture times a color", 0, 0, 50, 75, 100);

	RGL.rgl_glEnable(RGL_BLEND);
	RGL.rgl_glBlendFunc(RGL_SRC_ALPHA, RGL_ONE_MINUS_SRC_ALPHA);
	square(0.5f, 0.0f, 255, 255, 255, 128);
	square_draw();
	check("blended by half", 0, 0, 128, 128, 128);

	RGL.rgl_glEnable(RGL_DEPTH_TEST);
	RGL.rgl_glDepthFunc(RGL_LEQUAL);
	square(0.5f, 0.990f, 0, 200, 0, 255);
	square_draw();
	square(0.5f, 0.991f, 200, 0, 0, 255);
	square_draw();
	check("behind another, far", 0, 0, 0, 200, 0);

	if (RGL.rgl_glLockArraysEXT)
	{
		static const unsigned short corners[6] = { 0, 1, 2, 0, 2, 3 };

		/* (larger than the window: ATI's lost such triangles) */
		square(6.0f, 0.0f, 0, 0, 200, 255);
		RGL.rgl_glLockArraysEXT(0, 4);
		RGL.rgl_glDrawElements(RGL_TRIANGLES, 6, RGL_UNSIGNED_SHORT, corners);
		RGL.rgl_glUnlockArraysEXT();
		check("locked arrays, cut by the window's edges", 0.7f, -0.7f, 0, 0, 200);
	}
	if (units() < 2)
		return;
	unit_begin(0, RGL_MODULATE);
	unit_begin(1, RGL_MODULATE);
	square(0.5f, 0.0f, 255, 255, 255, 255);
	square_draw();
	check("two textures", 0, 0, 78, 59, 39);
	if (retro_gl_capabilities.env_add)
	{
		unit_begin(0, RGL_MODULATE);
		unit_begin(1, RGL_ADD);
		square(0.5f, 0.0f, 128, 128, 128, 255);
		square_draw();
		check("one added to the other", 0, 0, 250, 175, 150);
	}
	if (!retro_gl_capabilities.env_combine)
		return;
	combine(0, RGL_MODULATE, RGL_TEXTURE, RGL_PRIMARY_COLOR, 0, 2);
	square(0.5f, 0.0f, 100, 100, 100, 255);
	square_draw();
	check("twice as bright", 0, 0, 78, 118, 157);
	combine(0, RGL_MODULATE, RGL_TEXTURE, RGL_PRIMARY_COLOR, 0, 4);
	square(0.5f, 0.0f, 64, 64, 64, 255);
	square_draw();
	check("four times", 0, 0, 100, 151, 201);
	unit_begin(0, RGL_MODULATE);
	combine(1, RGL_ADD_SIGNED, RGL_TEXTURE, RGL_PREVIOUS, 0, 1);
	square(0.5f, 0.0f, 255, 255, 255, 255);
	square_draw();
	check("added, less a half", 0, 0, 172, 122, 122);
	unit_begin(0, RGL_MODULATE);
	combine(1, RGL_INTERPOLATE, RGL_TEXTURE, RGL_PREVIOUS, RGL_PRIMARY_COLOR, 1);
	square(0.5f, 0.0f, 255, 255, 255, 128);
	square_draw();
	check("mixed by an alpha", 0, 0, 150, 125, 125);
	if (!retro_gl_has_extension("GL_ARB_texture_env_dot3") && !retro_gl_has_extension("GL_EXT_texture_env_dot3"))
		return;
	combine(0, 0x86AE /* DOT3_RGB */, RGL_TEXTURE, RGL_PRIMARY_COLOR, 0, 1);
	square(0.5f, 0.0f, 100, 150, 200, 255);
	square_draw();
	check("a bump's light", 0, 0, 102, 102, 102);
}

static void step_card(void)
{
	static unsigned long texels[256 * 256];
	int index;

	line("gl_vendor %s", (const char *)RGL.rgl_glGetString(RGL_VENDOR));
	line("gl_renderer %s", (const char *)RGL.rgl_glGetString(RGL_RENDERER));
	line("gl_version %s", (const char *)RGL.rgl_glGetString(RGL_VERSION));
	line("gl_extensions %.900s", (const char *)RGL.rgl_glGetString(RGL_EXTENSIONS));
	line("gl_bits depth %d stencil %d alpha %d", retro_gl_capabilities.depth_bits, retro_gl_capabilities.stencil_bits,
		retro_gl_capabilities.alpha_bits);
	line("gl_units %d", retro_gl_capabilities.texture_units);
	line("gl_texture_memory_kb %lu", retro_gl_texture_memory / 1024);
	line("gl_window %d %d", retro_device_area()[2], retro_device_area()[3]);
	settle();
	if (!gl_find())
	{
		line("the card's tests are left out: OpenGL has not all of their functions");
		return;
	}
	gl.PushAttrib(0x000fffff);
	gl.PushClientAttrib(0xffffffff);
	RGL.rgl_glGenTextures(units(), card_textures);
	for (index = 0; index < 256 * 256; index++)
		texels[index] = (index * 2654435761UL & 0x7f7f7f7fUL) + 0x40404040UL;
	checks();
	settle();

	for (index = 0; index < units(); index++)
	{
		unit_select(index);
		RGL.rgl_glBindTexture(RGL_TEXTURE_2D, card_textures[index]);
		RGL.rgl_glTexImage2D(RGL_TEXTURE_2D, 0, RGL_RGB5, 256, 256, 0, RGL_RGBA, RGL_UNSIGNED_BYTE, texels);
	}
	card_plain();
	square(1.0f, 0.0f, 200, 200, 200, 128);
	line("fill_plain_mpixels %.0f", fill_test());
	unit_begin(0, RGL_MODULATE);
	line("fill_one_texture_mpixels %.0f", fill_test());
	if (units() > 1)
	{
		unit_begin(1, RGL_MODULATE);
		line("fill_two_textures_mpixels %.0f", fill_test());
	}
	RGL.rgl_glEnable(RGL_BLEND);
	RGL.rgl_glBlendFunc(RGL_SRC_ALPHA, RGL_ONE_MINUS_SRC_ALPHA);
	line("fill_blended_mpixels %.0f", fill_test());
	RGL.rgl_glDisable(RGL_BLEND);
	RGL.rgl_glEnable(RGL_DEPTH_TEST);
	RGL.rgl_glDepthFunc(RGL_LEQUAL);
	RGL.rgl_glClear(RGL_DEPTH_BUFFER_BIT);
	line("fill_with_depth_mpixels %.0f", fill_test());
	RGL.rgl_glClearDepth(0.0);
	RGL.rgl_glClear(RGL_DEPTH_BUFFER_BIT);
	RGL.rgl_glClearDepth(1.0);
	line("fill_hidden_mpixels %.0f", fill_test());
	settle();

	card_plain();
	unit_begin(0, RGL_MODULATE);
	line("triangles_millions %.3f", vertices_test(FALSE));
	if (RGL.rgl_glLockArraysEXT)
		line("triangles_locked_millions %.3f", vertices_test(TRUE));
	if (units() > 1)
	{
		unit_begin(1, RGL_MODULATE);
		line("triangles_two_textures_millions %.3f", vertices_test(FALSE));
	}
	settle();

	card_plain();
	square(0.05f, 0.0f, 255, 255, 255, 255);
	unit_begin(0, RGL_MODULATE);
	line("upload_rgba8_mb_per_s %.1f", upload_test(RGL_RGBA8, RGL_RGBA, RGL_UNSIGNED_BYTE, 4, texels));
	line("upload_rgba8_to_16_bits_mb_per_s %.1f", upload_test(RGL_RGB5, RGL_RGBA, RGL_UNSIGNED_BYTE, 4, texels));
	if (retro_gl_capabilities.packed_texels)
	{
		line("upload_1555_mb_per_s %.1f", upload_test(RGL_RGB5_A1, RGL_BGRA, RGL_UNSIGNED_SHORT_1_5_5_5_REV, 2, texels));
		line("upload_4444_mb_per_s %.1f", upload_test(RGL_RGBA4, RGL_BGRA, RGL_UNSIGNED_SHORT_4_4_4_4_REV, 2, texels));
		line("upload_8888_mb_per_s %.1f", upload_test(RGL_RGBA8, RGL_BGRA, RGL_UNSIGNED_INT_8_8_8_8_REV, 4, texels));
	}
	{
		Uint64 started;

		card_wait();
		started = SDL_GetTicksNS();
		for (index = 0; index < 12; index++)
		{
			RGL.rgl_glClear(RGL_COLOR_BUFFER_BIT | RGL_DEPTH_BUFFER_BIT);
			platform_video_swap();
		}
		card_wait();
		line("clear_and_swap_ms %.2f", seconds_since(started) * 1000.0 / 12);
	}
	RGL.rgl_glDeleteTextures(units(), card_textures);
	gl.PopClientAttrib();
	gl.PopAttrib();
	retro_device_state_forget();
	line("gl_error %u", (unsigned)RGL.rgl_glGetError());
}

/* ---------- a picture: small, its rows as PNG's "up" filter has them, packed
by zlib, in the letters of base 64 */

static BOOL picture_wanted;

void retro_benchmark_picture(const int *area)
{
	static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	unsigned long size = PICTURE_WIDTH * PICTURE_HEIGHT * 3, packed_size = size + size / 100 + 64, index;
	unsigned char *pixels, *small, *packed;
	int x, y, channel;

	if (!picture_wanted)
		return;
	picture_wanted = FALSE;
	if (!gl.ReadPixels && !gl_find())
	{
		line("no picture: OpenGL cannot read it back");
		return;
	}
	pixels = malloc((size_t)area[2] * area[3] * 4);
	small = malloc(size);
	packed = malloc(packed_size);
	if (pixels && small && packed)
	{
		gl.ReadPixels(area[0], area[1], area[2], area[3], RGL_RGBA, RGL_UNSIGNED_BYTE, pixels);
		for (y = 0; y < PICTURE_HEIGHT; y++)
		{
			/* (OpenGL's rows are from the bottom) */
			const unsigned char *upper = pixels + (area[3] - 1 - (2 * y) * area[3] / (2 * PICTURE_HEIGHT)) * area[2] * 4;
			const unsigned char *lower = pixels + (area[3] - 1 - (2 * y + 1) * area[3] / (2 * PICTURE_HEIGHT)) * area[2] * 4;

			for (x = 0; x < PICTURE_WIDTH; x++)
			{
				int left = 2 * x * area[2] / (2 * PICTURE_WIDTH) * 4, right = (2 * x + 1) * area[2] / (2 * PICTURE_WIDTH) * 4;

				for (channel = 0; channel < 3; channel++)
					small[(y * PICTURE_WIDTH + x) * 3 + channel] = (unsigned char)((upper[left + channel] +
						upper[right + channel] + lower[left + channel] + lower[right + channel] + 2) / 4 & 0xfc);
			}
		}
		for (index = size - 1; index >= PICTURE_WIDTH * 3; index--)
			small[index] = (unsigned char)(small[index] - small[index - PICTURE_WIDTH * 3]);
		if (!compress2(packed, &packed_size, small, size, 6))
		{
			line("picture %d %d %lu", PICTURE_WIDTH, PICTURE_HEIGHT, packed_size);
			packed[packed_size] = packed[packed_size + 1] = 0;
			for (index = 0; index < packed_size;)
			{
				char row[80];
				int at = 0;

				while (at < 76 && index < packed_size)
				{
					unsigned long bits = (unsigned long)packed[index] << 16 | (unsigned long)packed[index + 1] << 8 |
						packed[index + 2];

					row[at++] = letters[bits >> 18];
					row[at++] = letters[bits >> 12 & 63];
					row[at++] = letters[bits >> 6 & 63];
					row[at++] = letters[bits & 63];
					index += 3;
				}
				row[at] = 0;
				write_text(row);
			}
			line("picture_end");
		}
	}
	else
		line("no picture: no memory for it");
	free(pixels);
	free(small);
	free(packed);
}

/* ---------- the scenes */

struct scene
{
	const char *map, *path;
	/* the tick to look at (30 a second); and whether at every detail */
	long tick;
	BOOL all_details, multiplayer;
};

/* (the moments with the most to draw, or most like the rest of a level) */
static const struct scene scenes[] =
{
	{ "bloodgulch", "levels\\test\\bloodgulch\\bloodgulch", 90, TRUE, TRUE },
	{ "b30", "levels\\b30\\b30", 1900, TRUE, FALSE },
	{ "a30", "levels\\a30\\a30", 1500, FALSE, FALSE },
	{ "c10", "levels\\c10\\c10", 1500, FALSE, FALSE },
	{ "d20", "levels\\d20\\d20", 1500, FALSE, FALSE },
	{ "a10", "levels\\a10\\a10", 1500, FALSE, FALSE },
	{ "sidewinder", "levels\\test\\sidewinder\\sidewinder", 90, FALSE, TRUE },
};

enum { SCENE_COUNT = sizeof(scenes) / sizeof(scenes[0]), FIRST_SCENE_STEP = 2 };

static enum
{
	_phase_start,
	_phase_begin,
	_phase_loading,
	_phase_forward,
	_phase_settle,
	_phase_measure,
	_phase_picture,
	_phase_finished,
} phase;

static int step;
static Uint64 phase_started, frame_started, measure_started, mix_started;
static int frames, machine_detail, detail_index;
static unsigned long frame_times[MEASURED_FRAMES];
static struct retro_texture_statistics textures_before;

static const char *const detail_names[] = { "low", "reduced", "full" };

static void phase_begin(int next)
{
	phase = next;
	phase_started = SDL_GetTicksNS();
	frames = 0;
}

static void command(const char *text)
{
	if (!hs_compile_and_evaluate(text))
		line("the game refused: %s", text);
}

static int compare(const void *one, const void *other)
{
	unsigned long a = *(const unsigned long *)one, b = *(const unsigned long *)other;

	return a < b ? -1 : a > b;
}

static void measure_begin(void)
{
	struct retro_device_statistics unused;

	phase_begin(_phase_measure);
	sections_clear();
	retro_device_statistics(&unused);
	retro_textures_statistics(&textures_before);
	mix_started = dsound_sdl_mix_time;
	benchmark_measuring = 1;
	measure_started = frame_started = SDL_GetTicksNS();
}

static void measure_end(void)
{
	struct retro_device_statistics drawn;
	struct retro_texture_statistics textures;
	struct benchmark_section *section;
	double total = seconds_since(measure_started) * 1000.0;
	char text[1024];
	int index, at = 0;

	benchmark_measuring = 0;
	retro_device_statistics(&drawn);
	retro_textures_statistics(&textures);
	line("measured %s %s ticks %ld to %ld", scenes[step - FIRST_SCENE_STEP].map, detail_names[retro_detail()],
		game_time_get() - frames, game_time_get());
	line("frames %d", frames);
	line("frame_ms %.1f", total / frames);
	for (index = 0; index < frames; index++)
	{
		at += snprintf(text + at, sizeof(text) - at, " %lu", (frame_times[index] + 500) / 1000);
		if (index == frames - 1 || at > 100)
		{
			line("frame_times%s", text);
			at = 0;
		}
	}
	qsort(frame_times, frames, sizeof(frame_times[0]), compare);
	line("frame_middle_ms %.1f", frame_times[frames / 2] / 1000.0);
	line("frame_slow_ms %.1f", frame_times[frames * 95 / 100] / 1000.0);
	line("frame_slowest_ms %.1f", frame_times[frames - 1] / 1000.0);
	line("draws %lu", drawn.draws / frames);
	line("draws_left_out %lu", drawn.skipped / frames);
	line("vertices %lu", drawn.vertices / frames);
	line("judged %.1f", (double)drawn.judged / frames);
	line("combiner_runs %.1f", (double)drawn.combiner_runs / frames);
	line("vertex_programs_ms %.2f", drawn.vertex_time / 1e6 / frames);
	line("pixel_shaders_ms %.2f", drawn.pixel_time / 1e6 / frames);
	line("opengl_ms %.2f", drawn.submit_time / 1e6 / frames);
	line("swap_ms %.2f", drawn.swap_time / 1e6 / frames);
	line("sound_mix_ms %.2f", (dsound_sdl_mix_time - mix_started) / 1e6 / frames);
	for (section = sections; section; section = section->next)
	{
		if (section->count)
			line("section %s %.3f %.2f", section->name, section->time / 1e6 / frames, (double)section->count / frames);
	}
	line("textures_sent %lu", textures.uploads - textures_before.uploads);
	line("textures_sent_kb %lu", (textures.upload_bytes - textures_before.upload_bytes) / 1024);
	line("textures_kb a frame %lu kept %lu budget %lu", textures.frame_bytes / 1024, textures.all_bytes / 1024,
		textures.budget / 1024);
}

/* the details to look at, the machine's own first */
static BOOL detail_next(const struct scene *scene)
{
	if (!scene->all_details)
		return FALSE;
	detail_index++;
	if (detail_index > 2)
		return FALSE;
	retro_detail_change((machine_detail + detail_index) % 3);
	return TRUE;
}

static void finish(void)
{
	FILE *file;
	char path[600];

	line("");
	line("== the game's own log, its end");
	snprintf(path, sizeof(path), "%s/debug.txt", platform_data_root());
	file = fopen(path, "rb");
	if (file)
	{
		static char text[8192];
		size_t size;

		fseek(file, 0, SEEK_END);
		fseek(file, ftell(file) > (long)sizeof(text) ? -(long)sizeof(text) : -ftell(file), SEEK_END);
		size = fread(text, 1, sizeof(text), file);
		retro_benchmark_log(text, (unsigned long)size);
		retro_benchmark_log("\n", 1);
		fclose(file);
	}
	line("== end");
	complete = 1;
	settle();
	phase_begin(_phase_finished);
	platform_log("the benchmark is done");
#ifdef macintosh
	macos9_benchmark_done(1);
#endif
	exit(EXIT_SUCCESS);
}

/* a step begins, unless it was done before the machine stopped */
static BOOL step_begin(const char *name)
{
	if (step <= resume_after)
	{
		step++;
		return FALSE;
	}
	line("");
	line("== step %d %s", step, name);
	settle();
	return TRUE;
}

static void step_done(void)
{
	line("step_done %d", step);
	settle();
	step++;
	phase_begin(_phase_begin);
}

/* before each of the game's frames */
static void frame(void)
{
	const struct scene *scene = step >= FIRST_SCENE_STEP && step < FIRST_SCENE_STEP + SCENE_COUNT ?
		&scenes[step - FIRST_SCENE_STEP] : NULL;
	Uint64 now = SDL_GetTicksNS();

	frames++;
	switch (phase)
	{
	case _phase_start:
		/* (the menu's scene drawn a few times: OpenGL is there, the sound
		runs, and loading is over) */
		if (!main_menu_is_loaded() || frames < 20)
			return;
		machine_detail = retro_detail();
		line("detail_of_this_machine %s", detail_names[machine_detail]);
		phase_begin(_phase_begin);
		return;

	case _phase_begin:
		if (step == 0)
		{
			if (step_begin("the machine"))
			{
				step_machine();
				step_done();
			}
			return;
		}
		if (step == 1)
		{
			if (step_begin("the card"))
			{
				step_card();
				step_done();
			}
			return;
		}
		if (!scene)
		{
			finish();
			return;
		}
		{
			char text[256];
			FILE *file = map_open(scene->map);

			if (!file)
			{
				if (step > resume_after)
					line("== left out: %s is not installed", scene->map);
				step++;
				return;
			}
			fclose(file);
			snprintf(text, sizeof(text), "scene %s", scene->map);
			if (!step_begin(text))
				return;
			detail_index = 0;
			retro_detail_change(machine_detail);
			/* (a name that is no game's: the campaign's) */
			command(scene->multiplayer ? "game_variant slayer" : "game_variant none");
			snprintf(text, sizeof(text), "map_name %s", scene->path);
			command(text);
			phase_begin(_phase_loading);
		}
		return;

	case _phase_loading:
		if (now - phase_started > LOAD_SECONDS * 1000000000ULL)
		{
			line("it did not load");
			step_done();
			return;
		}
		/* (the level that asked for it is still there for a few frames) */
		if (frames < 3 || main_menu_is_loaded() || !game_in_progress() ||
			strcmp(cache_file_loaded_map_name(), scene->map) || game_time_get() < 3)
			return;
		line("load_seconds %.1f", (now - phase_started) / 1e9);
		settle();
		/* (nobody plays: the player is not to die meanwhile) */
		command("set cheat_deathless_player true");
		phase_begin(_phase_forward);
		return;

	case _phase_forward:
		if (game_time_get() < scene->tick && now - phase_started < FORWARD_SECONDS * 1000000000ULL)
		{
			debug_no_drawing = frames % FORWARD_DRAWN != 0;
			return;
		}
		debug_no_drawing = FALSE;
		line("forward %d ticks in %.1f s", frames, (now - phase_started) / 1e9);
		settle();
		phase_begin(_phase_settle);
		return;

	case _phase_settle:
		if (frames >= SETTLE_FRAMES)
			measure_begin();
		return;

	case _phase_measure:
		frame_times[frames - 1] = (unsigned long)((now - frame_started) / 1000);
		frame_started = now;
		if (frames < MEASURED_FRAMES && now - measure_started < MEASURED_SECONDS * 1000000000ULL)
			return;
		measure_end();
		picture_wanted = TRUE;
		phase_begin(_phase_picture);
		return;

	case _phase_picture:
		if (picture_wanted && frames < 10)
			return;
		picture_wanted = FALSE;
		settle();
		if (detail_next(scene))
			phase_begin(_phase_settle);
		else
			step_done();
		return;

	case _phase_finished:
		return;
	}
}

/* as OpenGL starts (retro_device.c) */
void retro_benchmark_start(void)
{
	const char *wanted = getenv("HALO_BENCHMARK");

	if (benchmark_running || !wanted || strcmp(wanted, "1"))
		return;
	benchmark_running = TRUE;
	report_begin();
	phase_begin(_phase_start);
	halo_frame_hook = frame;
}

/* without maps: the machine and its card, for whoever has a Mac and no disc of
the game */
void retro_benchmark_alone(void)
{
	const char *wanted = getenv("HALO_BENCHMARK");
	D3DDevice *device = NULL;

	if (!wanted || strcmp(wanted, "1"))
		return;
	Direct3D_CreateDevice(0, D3DDEVTYPE_HAL, NULL, 0, NULL, &device);
	line("detail_of_this_machine %s", detail_names[retro_detail()]);
	step = 0;
	if (step_begin("the machine"))
	{
		step_machine();
		step_done();
	}
	step = 1;
	if (retro_device_gl_ready() && step_begin("the card"))
	{
		step_card();
		step_done();
	}
	line("== no maps: the scenes are left out");
	finish();
}

#else

BOOL benchmark_running;

void retro_benchmark_picture(const int *area)
{
	(void)area;
}

void retro_benchmark_start(void)
{
}

#endif
