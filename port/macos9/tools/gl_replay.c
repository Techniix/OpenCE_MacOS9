/*
GL_REPLAY.C

Draws what tools/gl_recorder.c wrote down, with Mesa in memory, each frame to
a picture: gl_replay recording 640 480 picture-%ld.ppm

    cc -O2 -o gl_replay port/macos9/tools/gl_replay.c -lOSMesa -lm
*/

#define GL_GLEXT_PROTOTYPES
#include <GL/osmesa.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static FILE *input;
/* (GL_REPLAY_DRAWS=<frame>: that frame's drawing described) */
static int described;

static unsigned next(void)
{
	unsigned char bytes[4];

	if (fread(bytes, 1, 4, input) != 4)
		return 0xffffffff;
	return bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (unsigned)bytes[3] << 24;
}

static float real(void)
{
	unsigned bits = next();
	float value;

	memcpy(&value, &bits, 4);
	return value;
}

static void *bytes(unsigned size)
{
	void *data = size ? malloc(size) : NULL;

	if (size && fread(data, 1, size, input) != size)
		exit(1);
	return data;
}

static int get(unsigned name)
{
	int value = 0;

	glGetIntegerv(name, &value);
	return value;
}

static void describe(unsigned mode, unsigned count, unsigned arrays, const float *position, const float *texture,
	const unsigned char *color, unsigned vertices)
{
	static int number;
	int unit, value, was = get(GL_ACTIVE_TEXTURE);
	unsigned char uniform[4];

	if (!(arrays & 0x100))
	{
		float current[4];

		glGetFloatv(GL_CURRENT_COLOR, current);
		for (unit = 0; unit < 4; unit++)
			uniform[unit] = (unsigned char)(current[unit] * 255.0f + 0.5f);
		color = uniform;
	}
	printf("draw %d: mode %u, %u indices, arrays %x, at %g %g %g %g to %g %g, color %u %u %u %u, blend %d %x %x, "
		"alpha test %d %x %g, depth %d %x\n", number++, mode, count, arrays, position[0], position[1], position[2],
		position[3], position[(vertices > 2 ? 2 : 0) * 4], position[(vertices > 2 ? 2 : 0) * 4 + 1], color[0], color[1],
		color[2], color[3], glIsEnabled(GL_BLEND), get(GL_BLEND_SRC), get(GL_BLEND_DST), glIsEnabled(GL_ALPHA_TEST),
		get(GL_ALPHA_TEST_FUNC), (double)get(GL_ALPHA_TEST_REF), glIsEnabled(GL_DEPTH_TEST), get(GL_DEPTH_FUNC));
	for (unit = 0; unit < 4; unit++)
	{
		static const unsigned names[] = { GL_TEXTURE_ENV_MODE, GL_COMBINE_RGB, GL_SOURCE0_RGB, GL_SOURCE1_RGB,
			GL_SOURCE2_RGB, GL_COMBINE_ALPHA, GL_SOURCE0_ALPHA, GL_SOURCE1_ALPHA, GL_SOURCE2_ALPHA };
		unsigned index;

		glActiveTexture(GL_TEXTURE0 + unit);
		if (!glIsEnabled(GL_TEXTURE_2D))
			continue;
		printf("  unit %d: texture %d,", unit, get(GL_TEXTURE_BINDING_2D));
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &value);
		printf(" %d x", value);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &value);
		printf(" %d,", value);
		glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &value);
		printf(" format %x, filter", value);
		glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &value);
		printf(" %x, environment", value);
		for (index = 0; index < sizeof(names) / sizeof(*names); index++)
		{
			glGetTexEnviv(GL_TEXTURE_ENV, names[index], &value);
			printf(" %x", value);
		}
		/* GL_REPLAY_TEXTURES=1: and the texture, in texture-NUMBER.ppm */
		if (getenv("GL_REPLAY_TEXTURES"))
		{
			char name[64];
			unsigned char *texels;
			int width, height;
			FILE *file;

			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
			snprintf(name, sizeof(name), "texture-%d.ppm", get(GL_TEXTURE_BINDING_2D));
			texels = malloc((size_t)width * height * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glGetTexImage(GL_TEXTURE_2D, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
			file = fopen(name, "wb");
			if (file)
			{
				fprintf(file, "P6 %d %d 255\n", width, height);
				fwrite(texels, 3, (size_t)width * height, file);
				fclose(file);
			}
			free(texels);
		}
		if (arrays >> unit & 1)
			printf(", at %g %g", texture[unit * vertices * 4], texture[unit * vertices * 4 + 1]);
		printf("\n");
	}
	glActiveTexture(was);
}

/* GL_REPLAY_BIG_ENDIAN=1: a recording made by the PowerPC program, whose
texels of 16 bits are in its own order */
static void texels_turn(void *data, unsigned size, unsigned type)
{
	static int turn = -1;
	unsigned char *bytes = data, byte;
	unsigned at;

	if (turn < 0)
		turn = getenv("GL_REPLAY_BIG_ENDIAN") != NULL;
	if (!turn || type == GL_UNSIGNED_BYTE)
		return;
	for (at = 0; type == GL_UNSIGNED_INT_8_8_8_8_REV && at + 3 < size; at += 4)
	{
		byte = bytes[at], bytes[at] = bytes[at + 3], bytes[at + 3] = byte;
		byte = bytes[at + 1], bytes[at + 1] = bytes[at + 2], bytes[at + 2] = byte;
	}
	for (at = 0; type != GL_UNSIGNED_INT_8_8_8_8_REV && at + 1 < size; at += 2)
		byte = bytes[at], bytes[at] = bytes[at + 1], bytes[at + 1] = byte;
}

static void draw(void)
{
	unsigned mode = next(), vertices = next(), count = next(), arrays = next(), index;
	float *position = malloc(vertices * 16), *texture = malloc((size_t)vertices * 16 * 8);
	unsigned char *color = malloc(vertices * 4);
	unsigned *indices = malloc(count * 4);
	int unit, part;

	for (index = 0; index < vertices; index++)
	{
		for (part = 0; part < 4; part++)
			position[index * 4 + part] = real();
		if (arrays & 0x100 && fread(color + index * 4, 1, 4, input) != 4)
			exit(1);
		for (unit = 0; unit < 8; unit++)
			for (part = 0; arrays >> unit & 1 && part < 4; part++)
				texture[(unit * vertices + index) * 4 + part] = real();
	}
	for (index = 0; index < count; index++)
		indices[index] = next();
	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(4, GL_FLOAT, 0, position);
	(arrays & 0x100 ? glEnableClientState : glDisableClientState)(GL_COLOR_ARRAY);
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, color);
	for (unit = 0; unit < 8; unit++)
	{
		glClientActiveTexture(GL_TEXTURE0 + unit);
		(arrays >> unit & 1 ? glEnableClientState : glDisableClientState)(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(4, GL_FLOAT, 0, texture + unit * vertices * 4);
	}
	if (described)
		describe(mode, count, arrays, position, texture, color, vertices);
	glDrawElements(mode, (int)count, GL_UNSIGNED_INT, indices);
	free(position);
	free(texture);
	free(color);
	free(indices);
}

static void picture(const char *pattern, long frame, const unsigned char *pixels, int width, int height)
{
	char name[1024];
	FILE *output;
	int x, y;

	snprintf(name, sizeof(name), pattern, frame);
	output = fopen(name, "wb");
	fprintf(output, "P6 %d %d 255\n", width, height);
	glFinish();
	for (y = height - 1; y >= 0; y--)
		for (x = 0; x < width; x++)
			fwrite(pixels + (y * width + x) * 4, 1, 3, output);
	fclose(output);
	printf("%s\n", name);
}

int main(int count, char **arguments)
{
	int width, height;
	long frame = -1, commands = 0;
	unsigned char *pixels;

	if (count != 5 || !(input = fopen(arguments[1], "rb")))
		return fprintf(stderr, "usage: gl_replay recording width height picture-%%ld.ppm\n"), 2;
	width = atoi(arguments[2]);
	height = atoi(arguments[3]);
	pixels = malloc((size_t)width * height * 4);
	if (!OSMesaMakeCurrent(OSMesaCreateContextExt(OSMESA_RGBA, 24, 8, 0, NULL), pixels, GL_UNSIGNED_BYTE, width, height))
		return fprintf(stderr, "no OSMesa\n"), 1;
	for (;;)
	{
		unsigned command = next();

		if (feof(input))
			break;
		commands++;
		switch (command)
		{
		case 0: { unsigned a0 = next(); float a1 = real(); glAlphaFunc(a0, a1); break; }
		case 2: { unsigned a0 = next(); unsigned a1 = next(); glBindTexture(a0, a1); break; }
		case 3: { unsigned a0 = next(); unsigned a1 = next(); glBlendFunc(a0, a1); break; }
		case 4: { unsigned a0 = next(); glClear(a0); break; }
		case 5: { float a0 = real(); float a1 = real(); float a2 = real(); float a3 = real(); glClearColor(a0, a1, a2, a3); break; }
		case 6: { float a0 = real(); glClearDepth(a0); break; }
		case 7: { unsigned a0 = next(); glClearStencil(a0); break; }
		case 8: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); unsigned a3 = next(); glColor4ub(a0, a1, a2, a3); break; }
		case 9: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); unsigned a3 = next(); glColorMask(a0, a1, a2, a3); break; }
		case 11: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); unsigned a3 = next(); unsigned a4 = next(); unsigned a5 = next(); unsigned a6 = next(); unsigned a7 = next(); glCopyTexSubImage2D(a0, a1, a2, a3, a4, a5, a6, a7); break; }
		case 12: { unsigned a0 = next(); glCullFace(a0); break; }
		case 14: { unsigned a0 = next(); glDepthFunc(a0); break; }
		case 15: { unsigned a0 = next(); glDepthMask(a0); break; }
		case 16: { float a0 = real(); float a1 = real(); glDepthRange(a0, a1); break; }
		case 17: { unsigned a0 = next(); glDisable(a0); break; }
		case 21: { unsigned a0 = next(); glEnable(a0); break; }
		case 24: {  glFinish(); break; }
		case 25: {  glFlush(); break; }
		case 26: { unsigned a0 = next(); float a1 = real(); glFogf(a0, a1); break; }
		case 28: { unsigned a0 = next(); unsigned a1 = next(); glFogi(a0, a1); break; }
		case 29: { unsigned a0 = next(); glFrontFace(a0); break; }
		case 34: { unsigned a0 = next(); unsigned a1 = next(); glHint(a0, a1); break; }
		case 35: {  glLoadIdentity(); break; }
		case 36: { unsigned a0 = next(); glMatrixMode(a0); break; }
		case 37: { unsigned a0 = next(); unsigned a1 = next(); glPixelStorei(a0, a1); break; }
		case 38: { float a0 = real(); float a1 = real(); glPolygonOffset(a0, a1); break; }
		case 39: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); unsigned a3 = next(); glScissor(a0, a1, a2, a3); break; }
		case 40: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); glStencilFunc(a0, a1, a2); break; }
		case 41: { unsigned a0 = next(); glStencilMask(a0); break; }
		case 42: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); glStencilOp(a0, a1, a2); break; }
		case 45: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); glTexEnvi(a0, a1, a2); break; }
		case 47: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); glTexParameteri(a0, a1, a2); break; }
		case 50: { unsigned a0 = next(); unsigned a1 = next(); unsigned a2 = next(); unsigned a3 = next(); glViewport(a0, a1, a2, a3); break; }
		case 51: { unsigned a0 = next(); glActiveTextureARB(a0); break; }
		case _glDrawElements: draw(); break;
		case _glDeleteTextures:
		{
			unsigned left = next();

			while (left--)
			{
				unsigned name = next();

				glDeleteTextures(1, &name);
			}
			break;
		}
		case _glTexImage2D:
		{
			unsigned target = next(), level = next(), internal = next(), w = next(), h = next(), format = next(),
				type = next(), size = next();
			void *data = bytes(size);

			texels_turn(data, size, type);
			glTexImage2D(target, level, internal, w, h, 0, format, type, data);
			free(data);
			break;
		}
		case _glTexSubImage2D:
		{
			unsigned target = next(), level = next(), x = next(), y = next(), w = next(), h = next(), format = next(),
				type = next(), size = next();
			void *data = bytes(size);

			texels_turn(data, size, type);
			glTexSubImage2D(target, level, x, y, w, h, format, type, data);
			free(data);
			break;
		}
		case _glTexEnvfv:
		case _glFogfv:
		{
			unsigned target = next(), name = next();
			float values[4];
			int index;

			for (index = 0; index < 4; index++)
				values[index] = real();
			if (command == _glFogfv)
				glFogfv(name, values);
			else
				glTexEnvfv(target, name, values);
			break;
		}
		case _frame:
			if (frame >= 0)
				picture(arguments[4], frame, pixels, width, height);
			frame = next();
			described = getenv("GL_REPLAY_DRAWS") && atol(getenv("GL_REPLAY_DRAWS")) == frame;
			break;
		default:
			return fprintf(stderr, "command %u after %ld\n", command, commands), 1;
		}
	}
	if (frame >= 0)
		picture(arguments[4], frame, pixels, width, height);
	printf("%ld commands, OpenGL error %#x\n", commands, glGetError());
	return 0;
}
