/*
GL_RECORDER.C

An OpenGL that writes down what port/retro_gl asks of it, for
tools/bench_game.py --retro's programs, whose machine has no display: the
textures and the state from the start, and the drawing of the frames that
HALO_GL_RECORD_FRAMES="<first> <last>" names, to the file HALO_GL_RECORD
names. tools/gl_replay.c draws it. It says it is a card of the time's, on Mac
OS 9: OpenGL 1.2 with HALO_GL_UNITS texture units (3, a Radeon's).

The numbers are little-endian longs, whichever machine writes them. (Half of
the file is made from retro_gl.h's list of functions.)
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#ifndef GL_RECORDER_ALONE
#include <SDL3/SDL.h>
#endif

#include "retro_gl.h"

enum
{
	_glBegin = 1,
	_glColorPointer = 10,
	_glDeleteTextures = 13,
	_glDisableClientState = 18,
	_glDrawArrays = 19,
	_glDrawElements = 20,
	_glEnableClientState = 22,
	_glEnd = 23,
	_glFogfv = 27,
	_glGenTextures = 30,
	_glGetError = 31,
	_glGetIntegerv = 32,
	_glGetString = 33,
	_glTexCoordPointer = 43,
	_glTexEnvfv = 44,
	_glTexImage2D = 46,
	_glTexSubImage2D = 48,
	_glVertexPointer = 49,
	_glClientActiveTextureARB = 52,
	_frame = 1000,
};

static int file = -1;
static int wanted;
static long frame;
static unsigned char buffer[1 << 20];
static unsigned long used;

static void flush(void)
{
	if (file >= 0 && used)
		write(file, buffer, used);
	used = 0;
}

static void put_bytes(const void *data, unsigned long size)
{
	const unsigned char *bytes = data;

	while (size && file >= 0)
	{
		unsigned long part = sizeof(buffer) - used < size ? sizeof(buffer) - used : size;

		memcpy(buffer + used, bytes, part);
		used += part;
		bytes += part;
		size -= part;
		if (used == sizeof(buffer))
			flush();
	}
}

static void put(unsigned long value)
{
	unsigned char bytes[4];

	bytes[0] = (unsigned char)value;
	bytes[1] = (unsigned char)(value >> 8);
	bytes[2] = (unsigned char)(value >> 16);
	bytes[3] = (unsigned char)(value >> 24);
	put_bytes(bytes, 4);
}

static void put_real(float value)
{
	unsigned int bits;

	memcpy(&bits, &value, 4);
	put(bits);
}

static void glAlphaFunc_(RGLenum func, RGLfloat ref) { put(0); put((unsigned long)func); put_real((float)ref); }
static void glBindTexture_(RGLenum target, RGLuint texture) { put(2); put((unsigned long)target); put((unsigned long)texture); }
static void glBlendFunc_(RGLenum sfactor, RGLenum dfactor) { put(3); put((unsigned long)sfactor); put((unsigned long)dfactor); }
static void glClear_(RGLbitfield mask) { if (!wanted) return; put(4); put((unsigned long)mask); }
static void glClearColor_(RGLfloat red, RGLfloat green, RGLfloat blue, RGLfloat alpha) { put(5); put_real((float)red); put_real((float)green); put_real((float)blue); put_real((float)alpha); }
static void glClearDepth_(RGLdouble depth) { put(6); put_real((float)depth); }
static void glClearStencil_(RGLint s) { put(7); put((unsigned long)s); }
static void glColor4ub_(RGLubyte red, RGLubyte green, RGLubyte blue, RGLubyte alpha) { put(8); put((unsigned long)red); put((unsigned long)green); put((unsigned long)blue); put((unsigned long)alpha); }
static void glColorMask_(RGLboolean red, RGLboolean green, RGLboolean blue, RGLboolean alpha) { put(9); put((unsigned long)red); put((unsigned long)green); put((unsigned long)blue); put((unsigned long)alpha); }
static void glCopyTexSubImage2D_(RGLenum target, RGLint level, RGLint xoffset, RGLint yoffset, RGLint x, RGLint y, 		RGLsizei width, RGLsizei height) { if (!wanted) return; put(11); put((unsigned long)target); put((unsigned long)level); put((unsigned long)xoffset); put((unsigned long)yoffset); put((unsigned long)x); put((unsigned long)y); put((unsigned long)width); put((unsigned long)height); }
static void glCullFace_(RGLenum mode) { put(12); put((unsigned long)mode); }
static void glDepthFunc_(RGLenum func) { put(14); put((unsigned long)func); }
static void glDepthMask_(RGLboolean flag) { put(15); put((unsigned long)flag); }
static void glDepthRange_(RGLdouble near_value, RGLdouble far_value) { put(16); put_real((float)near_value); put_real((float)far_value); }
static void glDisable_(RGLenum cap) { put(17); put((unsigned long)cap); }
static void glEnable_(RGLenum cap) { put(21); put((unsigned long)cap); }
static void glFinish_(void) { put(24); }
static void glFlush_(void) { put(25); }
static void glFogf_(RGLenum pname, RGLfloat param) { put(26); put((unsigned long)pname); put_real((float)param); }
static void glFogi_(RGLenum pname, RGLint param) { put(28); put((unsigned long)pname); put((unsigned long)param); }
static void glFrontFace_(RGLenum mode) { put(29); put((unsigned long)mode); }
static void glHint_(RGLenum target, RGLenum mode) { put(34); put((unsigned long)target); put((unsigned long)mode); }
static void glLoadIdentity_(void) { put(35); }
static void glMatrixMode_(RGLenum mode) { put(36); put((unsigned long)mode); }
static void glPixelStorei_(RGLenum pname, RGLint param) { put(37); put((unsigned long)pname); put((unsigned long)param); }
static void glPolygonOffset_(RGLfloat factor, RGLfloat units) { put(38); put_real((float)factor); put_real((float)units); }
static void glScissor_(RGLint x, RGLint y, RGLsizei width, RGLsizei height) { put(39); put((unsigned long)x); put((unsigned long)y); put((unsigned long)width); put((unsigned long)height); }
static void glStencilFunc_(RGLenum func, RGLint ref, RGLuint mask) { put(40); put((unsigned long)func); put((unsigned long)ref); put((unsigned long)mask); }
static void glStencilMask_(RGLuint mask) { put(41); put((unsigned long)mask); }
static void glStencilOp_(RGLenum fail, RGLenum zfail, RGLenum zpass) { put(42); put((unsigned long)fail); put((unsigned long)zfail); put((unsigned long)zpass); }
static void glTexEnvi_(RGLenum target, RGLenum pname, RGLint param) { put(45); put((unsigned long)target); put((unsigned long)pname); put((unsigned long)param); }
static void glTexParameteri_(RGLenum target, RGLenum pname, RGLint param) { put(47); put((unsigned long)target); put((unsigned long)pname); put((unsigned long)param); }
static void glViewport_(RGLint x, RGLint y, RGLsizei width, RGLsizei height) { put(50); put((unsigned long)x); put((unsigned long)y); put((unsigned long)width); put((unsigned long)height); }
static void glActiveTextureARB_(RGLenum texture) { put(51); put((unsigned long)texture); }

/* ---------- the arrays, written with what draws them */

static struct
{
	const unsigned char *pointer;
	long stride;
	int enabled, size;
} position, color, texture[8];
static int client_unit;

static void glVertexPointer_(RGLint size, RGLenum type, RGLsizei stride, const RGLvoid *pointer)
{
	(void)size;
	(void)type;
	position.pointer = pointer;
	position.stride = stride;
}

static void glColorPointer_(RGLint size, RGLenum type, RGLsizei stride, const RGLvoid *pointer)
{
	(void)size;
	(void)type;
	color.pointer = pointer;
	color.stride = stride;
}

static void glTexCoordPointer_(RGLint size, RGLenum type, RGLsizei stride, const RGLvoid *pointer)
{
	(void)type;
	texture[client_unit].size = size;
	texture[client_unit].pointer = pointer;
	texture[client_unit].stride = stride;
}

static void glClientActiveTextureARB_(RGLenum unit)
{
	client_unit = (int)(unit - RGL_TEXTURE0) & 7;
}

static void client_state(RGLenum array, int enabled)
{
	if (array == RGL_VERTEX_ARRAY)
		position.enabled = enabled;
	else if (array == RGL_COLOR_ARRAY)
		color.enabled = enabled;
	else
		texture[client_unit].enabled = enabled;
}

static void glEnableClientState_(RGLenum array) { client_state(array, 1); }
static void glDisableClientState_(RGLenum array) { client_state(array, 0); }

static void draw(RGLenum mode, long first, long last, long count, const RGLvoid *indices)
{
	long index;
	int unit;

	put(_glDrawElements);
	put(mode);
	put((unsigned long)(last - first + 1));
	put((unsigned long)count);
	for (unit = 0, index = 0; unit < 8; unit++)
		index |= (long)(texture[unit].enabled != 0) << unit;
	put((unsigned long)index | (unsigned long)(color.enabled != 0) << 8);
	for (index = first; index <= last; index++)
	{
		const float *place = (const float *)(position.pointer + index * position.stride);
		int part;

		for (part = 0; part < 4; part++)
			put_real(place[part]);
		if (color.enabled)
			put_bytes(color.pointer + index * color.stride, 4);
		for (unit = 0; unit < 8; unit++)
		{
			if (!texture[unit].enabled)
				continue;
			place = (const float *)(texture[unit].pointer + index * texture[unit].stride);
			for (part = 0; part < 4; part++)
				put_real(part < texture[unit].size ? place[part] : part == 3 ? 1.0f : 0.0f);
		}
	}
	for (index = 0; index < count; index++)
		put((unsigned long)(indices ? ((const unsigned short *)indices)[index] - first : index));
}

static void glDrawArrays_(RGLenum mode, RGLint first, RGLsizei count)
{
	if (wanted && count > 0)
		draw(mode, first, (long)first + count - 1, count, NULL);
}

static void glDrawElements_(RGLenum mode, RGLsizei count, RGLenum type, const RGLvoid *indices)
{
	const unsigned short *shorts = indices;
	long first = 0xffff, last = 0, index;

	(void)type;
	if (!wanted || count <= 0)
		return;
	for (index = 0; index < count; index++)
	{
		if (shorts[index] < first)
			first = shorts[index];
		if (shorts[index] > last)
			last = shorts[index];
	}
	draw(mode, first, last, count, indices);
}

static void glBegin_(RGLenum mode) { (void)mode; }
static void glEnd_(void) { }

/* ---------- textures */

static void glGenTextures_(RGLsizei count, RGLuint *names)
{
	static RGLuint next = 1;

	while (count--)
		*names++ = next++;
}

static void glDeleteTextures_(RGLsizei count, const RGLuint *names)
{
	put(_glDeleteTextures);
	put((unsigned long)count);
	while (count--)
		put(*names++);
}

static unsigned long texel_bytes(RGLenum format, RGLenum type)
{
	return type != RGL_UNSIGNED_BYTE && type != RGL_UNSIGNED_INT_8_8_8_8_REV ? 2 : format == RGL_RGBA || format == RGL_BGRA ? 4 : format == RGL_RGB ? 3 : 1;
}

static void glTexImage2D_(RGLenum target, RGLint level, RGLint internal, RGLsizei width, RGLsizei height, RGLint border,
	RGLenum format, RGLenum type, const RGLvoid *pixels)
{
	unsigned long size = pixels ? (unsigned long)width * height * texel_bytes(format, type) : 0;

	(void)border;
	put(_glTexImage2D);
	put(target);
	put((unsigned long)level);
	put((unsigned long)internal);
	put((unsigned long)width);
	put((unsigned long)height);
	put(format);
	put(type);
	put(size);
	put_bytes(pixels, size);
}

static void glTexSubImage2D_(RGLenum target, RGLint level, RGLint x, RGLint y, RGLsizei width, RGLsizei height,
	RGLenum format, RGLenum type, const RGLvoid *pixels)
{
	unsigned long size = (unsigned long)width * height * texel_bytes(format, type);

	put(_glTexSubImage2D);
	put(target);
	put((unsigned long)level);
	put((unsigned long)x);
	put((unsigned long)y);
	put((unsigned long)width);
	put((unsigned long)height);
	put(format);
	put(type);
	put(size);
	put_bytes(pixels, size);
}

static void put_four(unsigned long function, RGLenum target, RGLenum name, const RGLfloat *values)
{
	int index;

	put(function);
	put(target);
	put(name);
	for (index = 0; index < 4; index++)
		put_real(values[index]);
}

static void glTexEnvfv_(RGLenum target, RGLenum name, const RGLfloat *values)
{
	put_four(_glTexEnvfv, target, name, values);
}

static void glFogfv_(RGLenum name, const RGLfloat *values)
{
	put_four(_glFogfv, 0, name, values);
}

/* ---------- what it says it is */

static RGLenum glGetError_(void)
{
	return 0;
}

static void glGetIntegerv_(RGLenum name, RGLint *value)
{
	const char *units = getenv("HALO_GL_UNITS");

	*value = name == RGL_MAX_TEXTURE_UNITS ? (units ? atoi(units) : 3) : name == RGL_MAX_TEXTURE_SIZE ? 1024 :
		name == 0x0D57 /* GL_STENCIL_BITS */ ? 8 : name == 0x0D56 /* GL_DEPTH_BITS */ ? 24 :
		name == 0x0D55 /* GL_ALPHA_BITS */ ? (getenv("HALO_GL_ALPHA") ? atoi(getenv("HALO_GL_ALPHA")) : 8) : 0;
}

static const RGLubyte *glGetString_(RGLenum name)
{
	return (const RGLubyte *)(name == RGL_VERSION ? "1.2.4" : name == RGL_VENDOR ? "OpenCE" :
		name == RGL_RENDERER ? "recorder" : "GL_ARB_multitexture GL_EXT_texture_env_combine GL_ARB_texture_env_combine "
		"GL_EXT_texture_env_add GL_ARB_texture_env_add GL_SGIS_texture_edge_clamp GL_EXT_stencil_wrap "
		"GL_EXT_bgra GL_APPLE_packed_pixel");
}

/* ---------- frames */

static void frame_begin(void)
{
	const char *frames = getenv("HALO_GL_RECORD_FRAMES");
	long first = 1, last = 0;

	if (frames)
		sscanf(frames, "%ld %ld", &first, &last);
	wanted = file >= 0 && frame >= first && frame <= last;
	if (wanted)
	{
		put(_frame);
		put((unsigned long)frame);
	}
}

static void frame_end(void)
{
	flush();
	frame++;
	frame_begin();
}

static void record_begin(void)
{
	const char *name = getenv("HALO_GL_RECORD");

	if (name)
		file = creat(name, 0644);
	frame_begin();
}

#ifndef GL_RECORDER_ALONE
/* ---------- in SDL's place (the linker's --wrap) */

SDL_FunctionPointer __wrap_SDL_GL_GetProcAddress(const char *name)
{
#define FIND(type, function, parameters) \
	if (!strcmp(name, #function)) \
		return (SDL_FunctionPointer)function##_;
	RETRO_GL_FUNCTIONS(FIND)
	RETRO_GL_MULTITEXTURE_FUNCTIONS(FIND)
	return NULL;
}

SDL_Window *__real_SDL_CreateWindow(const char *title, int width, int height, SDL_WindowFlags flags);

SDL_Window *__wrap_SDL_CreateWindow(const char *title, int width, int height, SDL_WindowFlags flags)
{
	return __real_SDL_CreateWindow(title, width, height, flags & ~(SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN));
}

SDL_GLContext __wrap_SDL_GL_CreateContext(SDL_Window *window)
{
	(void)window;
	record_begin();
	return (SDL_GLContext)&file;
}

bool __wrap_SDL_GL_MakeCurrent(SDL_Window *window, SDL_GLContext context)
{
	(void)window;
	(void)context;
	return true;
}

bool __wrap_SDL_GL_SetSwapInterval(int interval)
{
	(void)interval;
	return true;
}

bool __wrap_SDL_GL_SwapWindow(SDL_Window *window)
{
	(void)window;
	frame_end();
	return true;
}
#endif
