/*
RETRO_EFFECTS.C

Passes over a level that need more of the pixel shader than these cards
have, or a target other than the screen:

- the fog. The Xbox looks up how thick the air and the ground's fog are in two
  textures for each pixel, and makes a color and a share of it. Here each of
  them is a pass of its own, blended.
- the mask of its reflections: an alpha made of a texture's colors.
- the objects' shadows. The Xbox draws each object black, as the light sees it,
  into a texture that then lies on the level around it. Here the processor
  draws that small picture (nothing but which of its texels are covered).
*/

#include "retro_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum
{
	TABLE_COUNT = 4,
	MASK_SIZE = 64,
	/* a driver may still be drawing with the last ones */
	MASK_TEXTURES = 8,
};

/* ---------- the textures that are tables */

struct table
{
	DWORD data, format;
	unsigned long generation, last_used;
	unsigned long width, height;
	unsigned long *texels;
};

static struct table *table_get(const D3DBaseTexture *texture)
{
	static struct table tables[TABLE_COUNT];
	static unsigned long uses;
	struct table *table = &tables[0];
	unsigned long index, generation;

	if (!texture || !texture->Data)
		return NULL;
	generation = retro_texture_generation(texture);
	for (index = 0; index < TABLE_COUNT; index++)
	{
		if (tables[index].texels && tables[index].data == texture->Data && tables[index].format == texture->Format &&
			tables[index].generation == generation)
		{
			tables[index].last_used = ++uses;
			return &tables[index];
		}
		if (tables[index].last_used < table->last_used)
			table = &tables[index];
	}
	free(table->texels);
	memset(table, 0, sizeof(*table));
	table->texels = retro_texture_texels(texture, &table->width, &table->height);
	if (!table->texels || !table->width || !table->height)
		return NULL;
	table->data = texture->Data;
	table->format = texture->Format;
	table->generation = generation;
	table->last_used = ++uses;
	return table;
}

/* the blue and the alpha at a place in it, from 0 to 1, between its texels;
beyond its edges, the edge's */
static void table_read(const struct table *table, const float *coordinates, float *blue, float *alpha)
{
	float x = coordinates[0] * (float)table->width - 0.5f, y = coordinates[1] * (float)table->height - 0.5f;
	float most_x = (float)(table->width - 1), most_y = (float)(table->height - 1), share_x, share_y;
	float weights[4];
	unsigned long left, top, right, down, texels[4];
	int index;

	/* (a NaN too is the first texel) */
	x = x > 0.0f ? x < most_x ? x : most_x : 0.0f;
	y = y > 0.0f ? y < most_y ? y : most_y : 0.0f;
	left = (unsigned long)(int)x;
	top = (unsigned long)(int)y;
	right = left + 1 < table->width ? left + 1 : left;
	down = top + 1 < table->height ? top + 1 : top;
	share_x = x - (float)(int)left;
	share_y = y - (float)(int)top;
	texels[0] = table->texels[top * table->width + left];
	texels[1] = table->texels[top * table->width + right];
	texels[2] = table->texels[down * table->width + left];
	texels[3] = table->texels[down * table->width + right];
	weights[3] = share_x * share_y;
	weights[2] = share_y - weights[3];
	weights[1] = share_x - weights[3];
	weights[0] = 1.0f - share_x - weights[2];
	*blue = *alpha = 0.0f;
	for (index = 0; index < 4; index++)
	{
		*blue += weights[index] * (float)(int)(texels[index] & 0xff);
		*alpha += weights[index] * (float)(int)(texels[index] >> 24);
	}
	*blue *= 1.0f / 255.0f;
	*alpha *= 1.0f / 255.0f;
}

static unsigned char byte_of(float value)
{
	return (unsigned char)(value <= 0.0f ? 0 : value >= 1.0f ? 255 : (int)(value * 255.0f + 0.5f));
}

/* ---------- the fog (rasterizer_xbox_environment_fog.c) */

int retro_fog_shader(void)
{
	const DWORD *state = D3D__RenderState;

	return state[D3DRS_PSRGBINPUTS0] == 0x11180118 && state[D3DRS_PSALPHAINPUTS0] == 0x02191209 &&
		state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0x0C3D000F && state[D3DRS_PSFINALCOMBINERINPUTSEFG] == 0x0D243C00;
}

/* how thick a fog is by its texture's coordinates, as a texture of its own: the
air's by the alpha of the game's, the ground's a mix of its alpha and its blue
by how deep the eye is in it (in steps, not to make it again every frame) */
static RGLuint fog_texture(const D3DBaseTexture *texture, float alpha_share, float blue_share)
{
	enum { COUNT = 8, STEPS = 32 };
	static struct
	{
		DWORD data;
		unsigned long generation, last_used;
		int alpha, blue;
		RGLuint name;
	} mades[COUNT], *made = &mades[0];
	static unsigned long uses;
	const struct table *table;
	unsigned long generation = retro_texture_generation(texture), index;
	int alpha = (int)(alpha_share * STEPS + 0.5f), blue = (int)(blue_share * STEPS + 0.5f);
	unsigned char *rgba;

	for (index = 0; index < COUNT; index++)
	{
		if (mades[index].name && mades[index].data == texture->Data && mades[index].generation == generation &&
			mades[index].alpha == alpha && mades[index].blue == blue)
		{
			mades[index].last_used = ++uses;
			return mades[index].name;
		}
		if (mades[index].last_used < made->last_used)
			made = &mades[index];
	}
	if (!(table = table_get(texture)) || !(rgba = malloc(table->width * table->height * 4)))
		return 0;
	for (index = 0; index < table->width * table->height; index++)
	{
		int thick = ((int)(table->texels[index] >> 24) * alpha + (int)(table->texels[index] & 0xff) * blue) / STEPS;

		memset(rgba + index * 4, thick > 255 ? 255 : thick, 4);
	}
	retro_texture_make(&made->name, rgba, table->width, table->height, TRUE);
	free(rgba);
	made->data = texture->Data;
	made->generation = generation;
	made->alpha = alpha;
	made->blue = blue;
	made->last_used = ++uses;
	return made->name;
}

/* The Xbox's shader lays both fogs on at once. They are one after the other
here, the one that the eye is in last, which comes to the same. For each: the
stage whose coordinates it takes, its color (times how thick it gets) and its
picture, bound by retro_fog_bind. How many there are */
int retro_fog_passes(struct retro_fog_pass *passes)
{
	const DWORD *state = D3D__RenderState;
	const D3DBaseTexture *air = retro_device_texture(0), *ground = retro_device_texture(1);
	float most_air[4], most_ground[4], air_color[4], ground_color[4], most;
	int count = 0, order;

	/* (red, green, blue, alpha) */
	retro_color_to_floats(state[D3DRS_PSCONSTANT0_0], most_air);
	retro_color_to_floats(state[D3DRS_PSCONSTANT1_0], most_ground);
	retro_color_to_floats(state[D3DRS_PSCONSTANT0_0 + 1], air_color);
	retro_color_to_floats(state[D3DRS_PSCONSTANT1_0 + 1], ground_color);
	for (order = 0; order < 2; order++)
	{
		struct retro_fog_pass *pass = &passes[count];
		BOOL is_air = (air_color[3] >= 0.5f) == (order == 1);
		const float *color = is_air ? air_color : ground_color;
		int component;

		if (is_air)
		{
			most = most_air[0];
			if (most <= 0.004f || !air || !(pass->name = fog_texture(air, 1.0f, 0.0f)))
				continue;
		}
		else
		{
			most = most_ground[2] + most_ground[3];
			if (most <= 0.004f || !ground ||
				!(pass->name = fog_texture(ground, most_ground[2] / most, most_ground[3] / most)))
				continue;
		}
		most = most > 1.0f ? 1.0f : most;
		pass->stage = is_air ? 0 : 1;
		for (component = 0; component < 3; component++)
			pass->color[component] = byte_of(color[component] * most);
		pass->color[3] = byte_of(most);
		count++;
	}
	return count;
}

/* (what lies close is in no fog yet. The tables rise one way along each side, so
the corners of what the vertices span say it for all between them) */
int retro_fog_reaches(const struct retro_fog_pass *pass, const struct retro_vertex *vertices, unsigned long count)
{
	const struct table *table = table_get(retro_device_texture(pass->stage));
	const float *first = vertices[0].texture[pass->stage];
	float least[2], most[2];
	unsigned long vertex;
	int corner;

	if (!table)
		return TRUE;
	least[0] = most[0] = first[0];
	least[1] = most[1] = first[1];
	for (vertex = 1; vertex < count; vertex++)
	{
		const float *at = vertices[vertex].texture[pass->stage];

		if (at[0] < least[0])
			least[0] = at[0];
		if (at[0] > most[0])
			most[0] = at[0];
		if (at[1] < least[1])
			least[1] = at[1];
		if (at[1] > most[1])
			most[1] = at[1];
	}
	for (corner = 0; corner < 4; corner++)
	{
		float place[2], blue, alpha;

		place[0] = corner & 1 ? most[0] : least[0];
		place[1] = corner & 2 ? most[1] : least[1];
		table_read(table, place, &blue, &alpha);
		if ((pass->stage ? alpha > blue ? alpha : blue : alpha) * (float)(int)pass->color[3] > 1.5f)
			return TRUE;
	}
	return FALSE;
}

/* ---------- how much of a level's reflections is seen */

/* (_rasterizer_environment_reflection_lightmap_masks_begin: where the lightmap
is dark, so is what the wall mirrors. It goes into the screen's alpha) */
int retro_mirror_mask_shader(void)
{
	const DWORD *state = D3D__RenderState;

	return state[D3DRS_PSRGBINPUTS0] == 0x08010000 && state[D3DRS_PSALPHAINPUTS0 + 1] == 0x2C120C20 &&
		state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0;
}

/* The mask is how bright the lightmap's colors are, which these cards cannot
make an alpha of: a texture has it, half as large. FALSE where there is none */
int retro_mirror_mask_prepare(void)
{
	enum { COUNT = 48, STEPS = 16 };
	static struct
	{
		DWORD data;
		unsigned long generation, last_used;
		int least;
		RGLuint name;
	} mades[COUNT], *made = &mades[0];
	static unsigned long uses;
	const DWORD *state = D3D__RenderState;
	const D3DBaseTexture *texture = retro_device_texture(0);
	unsigned long generation, index, width, height, across, down, x, y, *texels;
	float share[4], least_share[4];
	unsigned char *rgba;
	int least;

	if (!texture || !texture->Data)
		return FALSE;
	retro_color_to_floats(state[D3DRS_PSCONSTANT0_0], share);
	retro_color_to_floats(state[D3DRS_PSCONSTANT1_0], least_share);
	least = (int)(least_share[3] * STEPS + 0.5f);
	generation = retro_texture_generation(texture);
	for (index = 0; index < COUNT; index++)
	{
		if (mades[index].name && mades[index].data == texture->Data && mades[index].generation == generation &&
			mades[index].least == least)
		{
			mades[index].last_used = ++uses;
			retro_pixel_bind_plain(mades[index].name);
			return TRUE;
		}
		if (mades[index].last_used < made->last_used)
			made = &mades[index];
	}
	texels = retro_texture_texels(texture, &width, &height);
	if (!texels)
		return FALSE;
	across = width > 16 ? 2 : 1;
	down = height > 16 ? 2 : 1;
	rgba = malloc((width / across) * (height / down) * 4);
	if (!rgba)
	{
		free(texels);
		return FALSE;
	}
	for (y = 0; y < height / down; y++)
	{
		for (x = 0; x < width / across; x++)
		{
			unsigned long texel = texels[y * down * width + x * across];
			float bright = (float)(int)(texel >> 16 & 0xff) * share[0] + (float)(int)(texel >> 8 & 0xff) * share[1] +
				(float)(int)(texel & 0xff) * share[2];

			bright = bright > 255.0f ? 255.0f : bright;
			memset(&rgba[(y * (width / across) + x) * 4],
				(int)(bright + (255.0f - bright) * (float)least / STEPS + 0.5f), 4);
		}
	}
	free(texels);
	retro_texture_make(&made->name, rgba, width / across, height / down, FALSE);
	free(rgba);
	made->data = texture->Data;
	made->generation = generation;
	made->least = least;
	made->last_used = ++uses;
	retro_pixel_bind_plain(made->name);
	return TRUE;
}

/* ---------- the shadows (rasterizer_xbox_shadows.c) */

static unsigned char mask[MASK_SIZE][MASK_SIZE];
static BOOL mask_stale = TRUE, mask_drawn, mask_sent;
static RGLuint mask_names[MASK_TEXTURES];
static int mask_name;

/* an object is being drawn as the light sees it */
int retro_shadow_model_shader(void)
{
	const DWORD *state = D3D__RenderState;

	return state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0x00000020 && state[D3DRS_PSFINALCOMBINERINPUTSEFG] == 0x00001800;
}

/* its shadow is being laid on the level */
int retro_shadow_shader(void)
{
	const DWORD *state = D3D__RenderState;

	return state[D3DRS_PSRGBINPUTS0] == 0x14200000 && state[D3DRS_PSRGBINPUTS0 + 1] == 0x290C0821 &&
		state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0x0000002C;
}

/* another object's follows */
void retro_shadow_clear(void)
{
	mask_stale = TRUE;
}

static void triangle_fill(const float (*points)[2])
{
	float top = points[0][1], bottom = top;
	int row, last, index;

	for (index = 1; index < 3; index++)
	{
		top = points[index][1] < top ? points[index][1] : top;
		bottom = points[index][1] > bottom ? points[index][1] : bottom;
	}
	/* (a NaN fails here) */
	if (!(bottom > 0.0f) || !(top < (float)MASK_SIZE))
		return;
	row = top > 0.0f ? (int)top : 0;
	last = bottom < (float)(MASK_SIZE - 1) ? (int)bottom : MASK_SIZE - 1;
	for (; row <= last; row++)
	{
		/* (as far as any of the triangle reaches within the row: an arm or
		a barrel thinner than a texel is still there) */
		float from = (float)row, to = from + 1.0f, left = 1.0e9f, right = -1.0e9f;
		int first, end;

		for (index = 0; index < 3; index++)
		{
			const float *a = points[index], *b = points[index == 2 ? 0 : index + 1];
			float low, high, x[2], swap;

			if (a[1] > b[1])
			{
				const float *other = a;

				a = b;
				b = other;
			}
			if (b[1] < from || a[1] > to)
				continue;
			low = a[1] > from ? a[1] : from;
			high = b[1] < to ? b[1] : to;
			swap = b[1] - a[1] > 0.001f ? (b[0] - a[0]) / (b[1] - a[1]) : 0.0f;
			x[0] = a[0] + (low - a[1]) * swap;
			x[1] = b[1] - a[1] > 0.001f ? a[0] + (high - a[1]) * swap : b[0];
			left = x[0] < left ? x[0] : left;
			left = x[1] < left ? x[1] : left;
			right = x[0] > right ? x[0] : right;
			right = x[1] > right ? x[1] : right;
		}
		if (!(right > 0.0f) || !(left < (float)MASK_SIZE))
			continue;
		first = left > 0.0f ? (int)left : 0;
		end = right < (float)(MASK_SIZE - 1) ? (int)right : MASK_SIZE - 1;
		if (end >= first)
			memset(&mask[row][first], 1, (size_t)(end - first + 1));
	}
}

/* a part of the object, whose vertices are where the light sees them */
void retro_shadow_model(const struct retro_vertex *vertices, unsigned long count, const unsigned short *indices,
	unsigned long index_count, BOOL strip)
{
	unsigned long index, step = strip ? 1 : 3, all = indices ? index_count : count;

	if (mask_stale)
	{
		memset(mask, 0, sizeof(mask));
		mask_stale = mask_drawn = FALSE;
	}
	mask_drawn = TRUE;
	mask_sent = FALSE;
	for (index = 0; index + 2 < all; index += step)
	{
		float points[3][2];
		int corner;

		if (indices && (indices[index] == indices[index + 1] || indices[index + 1] == indices[index + 2]))
			continue;
		for (corner = 0; corner < 3; corner++)
		{
			const float *position = vertices[indices ? indices[index + corner] : index + corner].position;

			if (position[3] <= 0.0f)
				break;
			points[corner][0] = (position[0] / position[3] * 0.5f + 0.5f) * MASK_SIZE;
			points[corner][1] = (0.5f - position[1] / position[3] * 0.5f) * MASK_SIZE;
		}
		if (corner == 3)
			triangle_fill((const float (*)[2])points);
	}
}

static void mask_send(void)
{
	static unsigned char rgba[MASK_SIZE * MASK_SIZE * 4];
	static unsigned char across[MASK_SIZE][MASK_SIZE];
	int x, y;

	/* soft: each texel a part of its neighbours' (1 2 2 2 1, both ways) */
	memset(across, 0, sizeof(across));
	for (y = 0; y < MASK_SIZE; y++)
		for (x = 2; x < MASK_SIZE - 2; x++)
			across[y][x] = (unsigned char)(mask[y][x - 2] + 2 * (mask[y][x - 1] + mask[y][x] + mask[y][x + 1]) + mask[y][x + 2]);
	memset(rgba, 0, sizeof(rgba));
	/* (nothing at the edges, which stand for all that is beyond them) */
	for (y = 2; y < MASK_SIZE - 2; y++)
	{
		for (x = 2; x < MASK_SIZE - 2; x++)
		{
			unsigned long sum = across[y - 2][x] + 2 * (across[y - 1][x] + across[y][x] + across[y + 1][x]) + across[y + 2][x];

			memset(&rgba[(y * MASK_SIZE + x) * 4], (int)(sum * 255 / 64), 4);
		}
	}
	mask_name = (mask_name + 1) % MASK_TEXTURES;
	retro_texture_make(&mask_names[mask_name], rgba, MASK_SIZE, MASK_SIZE, FALSE);
	mask_sent = TRUE;
}

/* the level's vertices under the shadow, whose colors are how dark it is
there; binds its picture. FALSE where there is none */
int retro_shadow_prepare(struct retro_vertex *vertices, unsigned long count)
{
	struct table *fade = table_get(retro_device_texture(1));
	unsigned long vertex;
	BOOL any = FALSE;

	if (mask_stale || !mask_drawn || !fade)
		return FALSE;
	for (vertex = 0; vertex < count; vertex++)
	{
		struct retro_vertex *at = &vertices[vertex];
		float blue, alpha;
		int component;

		table_read(fade, at->texture[1], &blue, &alpha);
		for (component = 0; component < 3; component++)
		{
			at->diffuse[component] = (unsigned char)((float)(int)at->diffuse[component] * (1.0f - blue) + 0.5f);
			any |= at->diffuse[component] != 0;
		}
		at->diffuse[3] = 255;
	}
	if (!any)
		return FALSE;
	if (!mask_sent)
		mask_send();
	retro_pixel_bind_plain(mask_names[mask_name]);
	return TRUE;
}
