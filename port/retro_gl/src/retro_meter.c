/*
RETRO_METER.C

The HUD's meters (shields, health, ammunition): the Xbox draws one with eight
combiner stages that compare each texel with how full the meter is, and
blends it with a constant color, neither of which these cards have. Here the
part of its bitmap that is drawn is made on the processor, as the combiners
would make it, into a texture of its own whenever the meter changes.

The bitmap's alpha is the meter's shape and its luminance the order it fills
in, so that the combiners have at most 256 answers, times the shape.
*/

#include "retro_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum
{
	BITMAP_COUNT = 4,
	MADE_COUNT = 12,
	/* what the combiners are set to: their constants, and the blend's */
	CONSTANT_COUNT = 17,
	SMALLEST = 16,
	LARGEST = 256
};

struct meter_bitmap
{
	DWORD data, format;
	unsigned long generation, last_used;
	unsigned long width, height;
	/* the order and the shape, a byte each */
	unsigned char *texels;
};

struct meter_made
{
	struct
	{
		DWORD data, format;
		DWORD constants[CONSTANT_COUNT];
		short left, top, width, height;
	} key;
	unsigned long generation, last_used;
	RGLuint name;
	RGLsizei texture_width, texture_height;
};

static struct meter_bitmap bitmaps[BITMAP_COUNT];
static struct meter_made mades[MADE_COUNT];
static unsigned long uses;

/* rasterizer_draw_screen_geometry's meter shader */
int retro_meter_shader(void)
{
	const DWORD *state = D3D__RenderState;

	return state[D3DRS_PSRGBINPUTS0] == 0x1120E820 && state[D3DRS_PSALPHAINPUTS0] == 0x12081208 &&
		state[D3DRS_PSRGBINPUTS0 + 1] == 0x3C011C02 && state[D3DRS_PSALPHAINPUTS0 + 1] == 0x6C200000 &&
		state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0x0C180000;
}

static struct meter_bitmap *bitmap_get(const D3DBaseTexture *texture)
{
	struct meter_bitmap *bitmap = NULL, *oldest = &bitmaps[0];
	unsigned long index, generation, *texels;

	for (index = 0; index < BITMAP_COUNT; index++)
	{
		if (bitmaps[index].texels && bitmaps[index].data == texture->Data && bitmaps[index].format == texture->Format)
			bitmap = &bitmaps[index];
		if (bitmaps[index].last_used < oldest->last_used)
			oldest = &bitmaps[index];
	}
	generation = retro_texture_generation(texture);
	if (!bitmap || bitmap->generation != generation)
	{
		if (!bitmap)
			bitmap = oldest;
		free(bitmap->texels);
		memset(bitmap, 0, sizeof(*bitmap));
		texels = retro_texture_texels(texture, &bitmap->width, &bitmap->height);
		if (!texels)
			return NULL;
		bitmap->texels = malloc(bitmap->width * bitmap->height * 2);
		for (index = 0; bitmap->texels && index < bitmap->width * bitmap->height; index++)
		{
			bitmap->texels[index * 2] = (unsigned char)(texels[index] & 0xff);
			bitmap->texels[index * 2 + 1] = (unsigned char)(texels[index] >> 24);
		}
		free(texels);
		if (!bitmap->texels)
			return NULL;
		bitmap->data = texture->Data;
		bitmap->format = texture->Format;
		bitmap->generation = generation;
	}
	bitmap->last_used = ++uses;
	return bitmap;
}

static unsigned char byte_of(float value)
{
	return (unsigned char)(value <= 0.0f ? 0 : value >= 1.0f ? 255 : (int)(value * 255.0f + 0.5f));
}

static BOOL made_draw(struct meter_made *made, const struct meter_bitmap *bitmap, const struct retro_vertex *vertex)
{
	DWORD tint = D3D__RenderState[D3DRS_BLENDCOLOR];
	/* what the combiners give a texel of each order, whole */
	unsigned char answers[256][4], known[256];
	unsigned char *rgba = calloc((size_t)(made->texture_width * made->texture_height), 4);
	int x, y, component;

	if (!rgba)
		return FALSE;
	memset(known, 0, sizeof(known));
	for (y = 0; y < made->key.height; y++)
	{
		for (x = 0; x < made->key.width; x++)
		{
			int from_x = made->key.left + x, from_y = made->key.top + y, order, shape;
			unsigned char *out = rgba + (y * made->texture_width + x) * 4;
			const unsigned char *texel;

			if (from_x < 0 || from_y < 0 || from_x >= (int)bitmap->width || from_y >= (int)bitmap->height)
				continue;
			texel = bitmap->texels + (from_y * bitmap->width + from_x) * 2;
			order = texel[0];
			shape = texel[1];
			/* (texels of no alpha are not drawn: retro_device.c's alpha test) */
			if (!shape)
				continue;
			if (!known[order])
			{
				float result[4];

				retro_pixel_meter(vertex, (float)order / 255.0f, result);
				for (component = 0; component < 3; component++)
					answers[order][component] = byte_of(result[component] *
						(float)(tint >> (16 - component * 8) & 0xff) / 255.0f);
				answers[order][3] = byte_of(result[3]);
				if (answers[order][3] < 16)
					answers[order][3] = 16;
				known[order] = 1;
			}
			for (component = 0; component < 3; component++)
				out[component] = (unsigned char)(answers[order][component] * shape / 255);
			out[3] = answers[order][3];
		}
	}
	retro_texture_make(&made->name, rgba, (unsigned long)made->texture_width, (unsigned long)made->texture_height, FALSE);
	free(rgba);
	return TRUE;
}

/* the meter the vertices (all of them, transformed) draw: its texture, bound
to the first unit, and their coordinates in it. FALSE: nothing to draw */
int retro_meter_prepare(struct retro_vertex *vertices, unsigned long count)
{
	const DWORD *state = D3D__RenderState;
	const D3DBaseTexture *texture = retro_device_texture(0);
	struct meter_bitmap *bitmap;
	struct meter_made *made = NULL, *oldest = &mades[0], wanted;
	float low[2] = { 1e30f, 1e30f }, high[2] = { -1e30f, -1e30f }, size[2];
	unsigned long vertex;
	int index, axis;

	if (!texture || !texture->Data || !count || !(bitmap = bitmap_get(texture)))
		return FALSE;
	/* (a texture of texels' coordinates has them so already) */
	size[0] = texture->Size ? 1.0f : (float)bitmap->width;
	size[1] = texture->Size ? 1.0f : (float)bitmap->height;
	for (vertex = 0; vertex < count; vertex++)
	{
		for (axis = 0; axis < 2; axis++)
		{
			float at = vertices[vertex].texture[0][axis] * size[axis];

			low[axis] = at < low[axis] ? at : low[axis];
			high[axis] = at > high[axis] ? at : high[axis];
		}
	}
	memset(&wanted, 0, sizeof(wanted));
	wanted.key.data = texture->Data;
	wanted.key.format = texture->Format;
	memcpy(wanted.key.constants, &state[D3DRS_PSCONSTANT0_0], 8 * sizeof(DWORD));
	memcpy(wanted.key.constants + 8, &state[D3DRS_PSCONSTANT1_0], 8 * sizeof(DWORD));
	wanted.key.constants[16] = state[D3DRS_BLENDCOLOR] ^ state[D3DRS_PSRGBINPUTS0 + 2];
	/* (a texel around it for the filter) */
	wanted.key.left = (short)(floorf(low[0]) - 1.0f);
	wanted.key.top = (short)(floorf(low[1]) - 1.0f);
	wanted.key.width = (short)(ceilf(high[0]) + 1.0f - (float)wanted.key.left);
	wanted.key.height = (short)(ceilf(high[1]) + 1.0f - (float)wanted.key.top);
	if (wanted.key.width < 1 || wanted.key.height < 1 || wanted.key.width > LARGEST || wanted.key.height > LARGEST)
		return FALSE;
	for (index = 0; index < MADE_COUNT; index++)
	{
		if (mades[index].name && mades[index].generation == bitmap->generation &&
			!memcmp(&mades[index].key, &wanted.key, sizeof(wanted.key)))
			made = &mades[index];
		if (mades[index].last_used < oldest->last_used)
			oldest = &mades[index];
	}
	if (!made)
	{
		made = oldest;
		made->key = wanted.key;
		made->generation = bitmap->generation;
		for (made->texture_width = SMALLEST; made->texture_width < wanted.key.width;)
			made->texture_width *= 2;
		for (made->texture_height = SMALLEST; made->texture_height < wanted.key.height;)
			made->texture_height *= 2;
		if (!made_draw(made, bitmap, &vertices[0]))
		{
			made->generation = ~bitmap->generation;
			return FALSE;
		}
	}
	made->last_used = ++uses;
	for (vertex = 0; vertex < count; vertex++)
	{
		vertices[vertex].texture[0][0] = (vertices[vertex].texture[0][0] * size[0] - (float)made->key.left) /
			(float)made->texture_width;
		vertices[vertex].texture[0][1] = (vertices[vertex].texture[0][1] * size[1] - (float)made->key.top) /
			(float)made->texture_height;
		memset(vertices[vertex].diffuse, 255, sizeof(vertices[vertex].diffuse));
	}
	retro_pixel_bind_plain(made->name);
	return TRUE;
}
