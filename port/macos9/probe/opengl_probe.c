/*
OPENGL_PROBE.C

What a Mac OS 9 machine's OpenGL offers the renderer (port/retro_gl): run it,
and it writes "OpenGL Probe.txt" beside itself. The report has

- the renderer, its version, extensions, texture units and largest texture;
- the texture environments the renderer uses or could use, each drawn on a
  small square and read back: a driver, or an emulated card, may name an
  extension and still draw it wrongly.

OpenGL is looked up in the system's OpenGLLibrary as the program runs, so
building needs no OpenGL SDK, and a machine without OpenGL gets a report that
says so.
*/

#include <Multiverse.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct __AGLPixelFormatRec *agl_format;
typedef struct __AGLContextRec *agl_context;

enum
{
	AGL_NONE = 0, AGL_RGBA = 4, AGL_DOUBLEBUFFER = 5, AGL_DEPTH_SIZE = 12, AGL_NO_RECOVERY = 72, AGL_ACCELERATED = 73,

	GL_QUADS = 0x0007, GL_NO_ERROR = 0,
	GL_COLOR_BUFFER_BIT = 0x4000,
	GL_MAX_TEXTURE_SIZE = 0x0D33, GL_TEXTURE_2D = 0x0DE1, GL_UNSIGNED_BYTE = 0x1401, GL_RGBA = 0x1908,
	GL_VENDOR = 0x1F00, GL_RENDERER = 0x1F01, GL_VERSION = 0x1F02, GL_EXTENSIONS = 0x1F03,
	GL_NEAREST = 0x2600, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801,
	GL_MAX_TEXTURE_UNITS = 0x84E2, GL_TEXTURE0 = 0x84C0,

	GL_TEXTURE_ENV = 0x2300, GL_TEXTURE_ENV_MODE = 0x2200, GL_TEXTURE_ENV_COLOR = 0x2201,
	GL_MODULATE = 0x2100, GL_REPLACE = 0x1E01, GL_ADD = 0x0104,
	GL_COMBINE = 0x8570, GL_COMBINE_RGB = 0x8571, GL_RGB_SCALE = 0x8573, GL_ADD_SIGNED = 0x8574,
	GL_INTERPOLATE = 0x8575, GL_CONSTANT = 0x8576, GL_PRIMARY_COLOR = 0x8577, GL_PREVIOUS = 0x8578,
	GL_SOURCE0_RGB = 0x8580, GL_OPERAND0_RGB = 0x8590, GL_SRC_COLOR = 0x0300, GL_TEXTURE = 0x1702,
	GL_DOT3_RGB = 0x86AE
};

/* ---------- OpenGL, looked up */

#define FUNCTIONS(X) \
	X(agl_format, aglChoosePixelFormat, (const void *devices, int count, const int *attributes)) \
	X(agl_context, aglCreateContext, (agl_format format, agl_context share)) \
	X(unsigned char, aglSetDrawable, (agl_context context, CGrafPtr drawable)) \
	X(unsigned char, aglSetCurrentContext, (agl_context context)) \
	X(void, aglSwapBuffers, (agl_context context)) \
	X(unsigned char, aglDestroyContext, (agl_context context)) \
	X(int, aglGetError, (void)) \
	X(const char *, glGetString, (unsigned name)) \
	X(void, glGetIntegerv, (unsigned name, int *value)) \
	X(unsigned, glGetError, (void)) \
	X(void, glViewport, (int x, int y, int width, int height)) \
	X(void, glClearColor, (float red, float green, float blue, float alpha)) \
	X(void, glClear, (unsigned mask)) \
	X(void, glEnable, (unsigned capability)) \
	X(void, glDisable, (unsigned capability)) \
	X(void, glGenTextures, (int count, unsigned *names)) \
	X(void, glBindTexture, (unsigned target, unsigned name)) \
	X(void, glTexParameteri, (unsigned target, unsigned name, int value)) \
	X(void, glTexImage2D, (unsigned target, int level, int internal, int width, int height, int border, \
		unsigned format, unsigned type, const void *texels)) \
	X(void, glTexEnvi, (unsigned target, unsigned name, int value)) \
	X(void, glTexEnvfv, (unsigned target, unsigned name, const float *values)) \
	X(void, glBegin, (unsigned mode)) \
	X(void, glEnd, (void)) \
	X(void, glColor3ub, (unsigned char red, unsigned char green, unsigned char blue)) \
	X(void, glTexCoord2f, (float s, float t)) \
	X(void, glVertex2f, (float x, float y)) \
	X(void, glReadPixels, (int x, int y, int width, int height, unsigned format, unsigned type, void *pixels)) \
	X(void, glFinish, (void))

#define X(type, name, parameters) static type (*p_##name) parameters;
FUNCTIONS(X)
#undef X
/* (ARB_multitexture's: absent on a card with one texture unit) */
static void (*p_glActiveTextureARB)(unsigned unit);
static void (*p_glMultiTexCoord2fARB)(unsigned unit, float s, float t);

static FILE *report;

static void line(const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vfprintf(report, format, arguments);
	va_end(arguments);
	fputc('\n', report);
	/* (kept if the machine stops at the next step) */
	fflush(report);
}

static void *symbol(ConnectionID library, const char *name)
{
	Str255 pascal_name;
	SymClass symbol_class;
	Ptr address = NULL;

	pascal_name[0] = (unsigned char)strlen(name);
	memcpy(pascal_name + 1, name, pascal_name[0]);
	return FindSymbol(library, pascal_name, &address, &symbol_class) == noErr ? (void *)address : NULL;
}

static int opengl_load(void)
{
	ConnectionID library;
	Ptr main_address;
	Str255 error_name;
	OSErr error;
	int missing = 0;

	error = GetSharedLibrary("\pOpenGLLibrary", 'pwpc', 1 /* load it, or refer to it if loaded */, &library,
		&main_address, error_name);
	if (error != noErr)
	{
		line("No OpenGL: OpenGLLibrary did not load (error %d).", error);
		return 0;
	}
	/* (a CFM symbol is a transition vector, which is what gcc calls through) */
#define X(type, name, parameters) \
	p_##name = (type (*) parameters)symbol(library, #name); \
	if (!p_##name) { line("Missing from OpenGLLibrary: %s", #name); missing++; }
	FUNCTIONS(X)
#undef X
	p_glActiveTextureARB = (void (*)(unsigned))symbol(library, "glActiveTextureARB");
	p_glMultiTexCoord2fARB = (void (*)(unsigned, float, float))symbol(library, "glMultiTexCoord2fARB");
	return !missing;
}

/* whether a whole name is in the extensions */
static int has(const char *name)
{
	const char *extensions = p_glGetString(GL_EXTENSIONS), *found = extensions;
	size_t length = strlen(name);

	while (found && (found = strstr(found, name)) != NULL)
	{
		if ((found == extensions || found[-1] == ' ') && (found[length] == ' ' || found[length] == 0))
			return 1;
		found += length;
	}
	return 0;
}

/* ---------- the drawing tests */

static int failures;
static WindowPtr window;
static agl_context context;
/* the units' textures, of the current context */
static unsigned textures[2];

/* an 8x8 texture of one colour, on a unit */
static void texture(int unit, int red, int green, int blue)
{
	static unsigned char texels[8 * 8 * 4];
	int i;

	if (p_glActiveTextureARB)
		p_glActiveTextureARB(GL_TEXTURE0 + unit);
	if (!textures[unit])
		p_glGenTextures(1, &textures[unit]);
	for (i = 0; i < 8 * 8; i++)
	{
		texels[i * 4] = red;
		texels[i * 4 + 1] = green;
		texels[i * 4 + 2] = blue;
		texels[i * 4 + 3] = 255;
	}
	p_glBindTexture(GL_TEXTURE_2D, textures[unit]);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
	p_glEnable(GL_TEXTURE_2D);
}

/* a combiner on the current unit: a function of up to three sources */
static void combine(int function, int source0, int source1, int source2, int scale)
{
	int sources[3], i;

	sources[0] = source0;
	sources[1] = source1;
	sources[2] = source2;
	p_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
	p_glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, function);
	p_glTexEnvi(GL_TEXTURE_ENV, GL_RGB_SCALE, scale);
	for (i = 0; i < 3 && sources[i]; i++)
	{
		p_glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB + i, sources[i]);
		p_glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB + i, GL_SRC_COLOR);
	}
}

/* draws the square with a vertex colour, reads its middle and compares; then
leaves both units as they start */
static void check(const char *name, int red, int green, int blue, int want_red, int want_green, int want_blue)
{
	/* (a 16-bit screen has five bits a colour) */
	enum { TOLERANCE = 14 };
	static const float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
	unsigned char pixel[4] = {0, 0, 0, 0};
	unsigned error;
	int i, passed;

	p_glClear(GL_COLOR_BUFFER_BIT);
	p_glBegin(GL_QUADS);
	p_glColor3ub(red, green, blue);
	for (i = 0; i < 4; i++)
	{
		if (p_glMultiTexCoord2fARB)
		{
			p_glMultiTexCoord2fARB(GL_TEXTURE0, corners[i][0], corners[i][1]);
			p_glMultiTexCoord2fARB(GL_TEXTURE0 + 1, corners[i][0], corners[i][1]);
		}
		else
			p_glTexCoord2f(corners[i][0], corners[i][1]);
		p_glVertex2f(corners[i][0] * 2 - 1, corners[i][1] * 2 - 1);
	}
	p_glEnd();
	p_glFinish();
	p_glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	error = p_glGetError();
	p_aglSwapBuffers(context);

#define NEAR(a, b) ((a) - (b) <= TOLERANCE && (b) - (a) <= TOLERANCE)
	passed = error == GL_NO_ERROR && NEAR(pixel[0], want_red) && NEAR(pixel[1], want_green) && NEAR(pixel[2], want_blue);
#undef NEAR
	failures += !passed;
	line("  %-4s %-36s got %3d %3d %3d, expected %3d %3d %3d%s", passed ? "ok" : "BAD", name, pixel[0], pixel[1],
		pixel[2], want_red, want_green, want_blue, error == GL_NO_ERROR ? "" : " (OpenGL error)");

	for (i = p_glActiveTextureARB ? 1 : 0; i >= 0; i--)
	{
		if (p_glActiveTextureARB)
			p_glActiveTextureARB(GL_TEXTURE0 + i);
		p_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		p_glDisable(GL_TEXTURE_2D);
	}
}

static void drawing_tests(int units)
{
	static const float quarter[4] = {0.25f, 0.25f, 0.25f, 1.0f};
	int add = has("GL_ARB_texture_env_add") || has("GL_EXT_texture_env_add");
	int combiners = has("GL_ARB_texture_env_combine") || has("GL_EXT_texture_env_combine");

	line("\nDrawing (read back from the card):");
	p_glViewport(0, 0, 64, 64);
	p_glClearColor(0, 0, 0, 1);

	check("vertex colour", 200, 100, 50, 200, 100, 50);
	texture(0, 128, 255, 64);
	check("texture x colour", 255, 128, 255, 128, 128, 64);
	if (add)
	{
		texture(0, 100, 50, 25);
		p_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
		check("texture + colour", 100, 100, 100, 200, 150, 125);
	}
	if (units > 1)
	{
		texture(1, 128, 128, 255);
		texture(0, 255, 128, 128);
		check("two textures multiplied", 255, 255, 255, 128, 64, 128);
	}
	if (combiners)
	{
		texture(0, 64, 100, 32);
		combine(GL_MODULATE, GL_TEXTURE, GL_PRIMARY_COLOR, 0, 2);
		check("texture x colour x 2 (detail maps)", 255, 128, 255, 128, 100, 64);
		texture(0, 200, 128, 60);
		combine(GL_ADD_SIGNED, GL_TEXTURE, GL_PRIMARY_COLOR, 0, 1);
		check("texture + colour - 0.5", 128, 128, 128, 200, 128, 60);
		texture(0, 200, 0, 100);
		p_glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, quarter);
		combine(GL_INTERPOLATE, GL_TEXTURE, GL_PRIMARY_COLOR, GL_CONSTANT, 1);
		check("blend by a constant", 0, 200, 100, 50, 150, 100);
		if (units > 1)
		{
			texture(1, 64, 128, 128);
			combine(GL_MODULATE, GL_TEXTURE, GL_PREVIOUS, 0, 2);
			texture(0, 200, 100, 50);
			check("two textures, the second x 2", 255, 255, 255, 100, 100, 50);
		}
	}
	if (has("GL_ARB_texture_env_dot3"))
	{
		texture(0, 128, 128, 255);
		combine(GL_DOT3_RGB, GL_TEXTURE, GL_PRIMARY_COLOR, 0, 1);
		check("dot product (bump maps)", 128, 128, 255, 255, 255, 255);
	}
	line("%s", failures ? "Some of these are wrong: the renderer must avoid them here." : "All correct.");
}

static void probe(int accelerated)
{
	int attributes[] = {AGL_RGBA, AGL_DOUBLEBUFFER, AGL_DEPTH_SIZE, 16, AGL_ACCELERATED, AGL_NO_RECOVERY, AGL_NONE};
	static const char *const wanted[] = {
		"GL_ARB_multitexture", "GL_ARB_texture_env_add", "GL_EXT_texture_env_add", "GL_ARB_texture_env_combine",
		"GL_EXT_texture_env_combine", "GL_ARB_texture_env_crossbar", "GL_ARB_texture_env_dot3",
		"GL_ATI_texture_env_combine3", "GL_NV_register_combiners", "GL_NV_register_combiners2", "GL_ATI_text_fragment_shader",
		"GL_ARB_texture_compression", "GL_EXT_texture_compression_s3tc", "GL_ARB_texture_cube_map",
		"GL_EXT_secondary_color", "GL_EXT_fog_coord", "GL_EXT_compiled_vertex_array", "GL_APPLE_packed_pixel",
	};
	agl_format format;
	int units = 1, size = 0;
	unsigned i;
	const char *text;

	if (!accelerated)
		attributes[4] = AGL_NONE;
	textures[0] = textures[1] = 0;
	line("\n==== %s ====", accelerated ? "Graphics card" : "Any renderer");
	format = p_aglChoosePixelFormat(NULL, 0, attributes);
	context = format ? p_aglCreateContext(format, NULL) : NULL;
	if (!context || !p_aglSetDrawable(context, (CGrafPtr)window) || !p_aglSetCurrentContext(context))
	{
		line("None (AGL error %d).", p_aglGetError());
		return;
	}

	line("Vendor:   %s", (text = p_glGetString(GL_VENDOR)) ? text : "?");
	line("Renderer: %s", (text = p_glGetString(GL_RENDERER)) ? text : "?");
	line("Version:  %s", (text = p_glGetString(GL_VERSION)) ? text : "?");
	if (has("GL_ARB_multitexture"))
		p_glGetIntegerv(GL_MAX_TEXTURE_UNITS, &units);
	else
		p_glActiveTextureARB = NULL, p_glMultiTexCoord2fARB = NULL;
	p_glGetIntegerv(GL_MAX_TEXTURE_SIZE, &size);
	line("Texture units: %d", units);
	line("Largest texture: %d", size);
	line("\nWhat the renderer looks for:");
	for (i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++)
		line("  %-3s %s", has(wanted[i]) ? "yes" : "no", wanted[i]);
	line("\nEvery extension:\n%s", (text = p_glGetString(GL_EXTENSIONS)) ? text : "?");
	drawing_tests(units);

	p_aglSetCurrentContext(NULL);
	p_aglSetDrawable(context, NULL);
	p_aglDestroyContext(context);
}

int main(void)
{
	Rect bounds;
	long system = 0, memory = 0;

	MaxApplZone();
	InitGraf(&qd.thePort);
	InitFonts();
	InitWindows();
	InitMenus();
	InitCursor();

	report = fopen("OpenGL Probe.txt", "w");
	if (!report)
	{
		SysBeep(10);
		return 1;
	}
	Gestalt('sysv', &system);
	Gestalt('ram ', &memory);
	line("OpenCE OpenGL probe\nMac OS %lx.%lx.%lx, %ld MB of memory", system >> 8, (system >> 4) & 15, system & 15,
		memory >> 20);

	if (opengl_load())
	{
		SetRect(&bounds, 60, 60, 124, 124);
		window = NewCWindow(NULL, &bounds, "\pProbe", true, 0, (WindowPtr)-1L, false, 0);
		SetPort(window);
		probe(1);
		if (failures || !context)
		{
			/* (what the software renderer makes of the same, to tell a card's
			fault from the test's) */
			failures = 0;
			probe(0);
		}
		DisposeWindow(window);
	}
	line("\nEnd of the report.");
	fclose(report);
	SysBeep(10);
	return 0;
}
