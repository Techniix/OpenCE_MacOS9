/*
RETRO_CROWNS.C

Trees far off, with fewer leaves, for display.old_card_detail "low".

The game's trees have one level of detail: one of sixty pixels takes as many
vertices as one next to the player, and a forest of them half of all that a
frame has. But a crown is many loose clumps of a few triangles. So a part of
the clumps is enough from far off, each made larger, that the crown covers
about what it did (stochastic simplification, as Cook and others had it).

What a crown is, is found from the triangles alone: many pieces, that share no
corner, of a few triangles each.
*/

#include "retro_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------- constants */

enum
{
	MAXIMUM_CROWNS = 256,
	CROWN_BUCKETS = 128,
	MINIMUM_CLUMPS = 16,
	/* of a clump, at the mean */
	MAXIMUM_CLUMP_TRIANGLES = 12,
	MAXIMUM_CROWN_VERTICES = 2048,
	SAMPLES = 4,
};

/* ---------- structures */

struct crown
{
	struct crown *next;
	/* what the game draws */
	const unsigned char *source;
	const WORD *source_indices;
	unsigned long source_count, stride, divisor;
	/* a few of its vertices, in case another map's are there now */
	unsigned long sample_vertices[SAMPLES];
	float samples[SAMPLES][3];
	/* what is drawn for it: none if it is no crown */
	struct retro_crown crown;
};

/* ---------- globals */

static struct crown *crown_buckets[CROWN_BUCKETS];
static struct crown crowns[MAXIMUM_CROWNS];
static int crown_count;

/* ---------- private code */

static int clump_find(unsigned short *parents, int vertex)
{
	while (parents[vertex] != vertex)
	{
		parents[vertex] = parents[parents[vertex]];
		vertex = parents[vertex];
	}
	return vertex;
}

static void clump_join(unsigned short *parents, int a, int b)
{
	a = clump_find(parents, a);
	b = clump_find(parents, b);
	if (a < b)
		parents[b] = (unsigned short)a;
	else
		parents[a] = (unsigned short)b;
}

/* triangle index of the strip or list, in the strip's winding */
static BOOL triangle_get(const WORD *indices, unsigned long index, BOOL strip, WORD *triangle)
{
	const WORD *corners = indices + (strip ? index : index * 3);

	triangle[0] = corners[0];
	triangle[1] = corners[strip && (index & 1) ? 2 : 1];
	triangle[2] = corners[strip && (index & 1) ? 1 : 2];
	return triangle[0] != triangle[1] && triangle[1] != triangle[2] && triangle[0] != triangle[2];
}

static void crown_build(struct crown *crown, unsigned long position_offset, BOOL strip)
{
	static unsigned short parents[MAXIMUM_CROWN_VERTICES], places[MAXIMUM_CROWN_VERTICES];
	static unsigned char used[MAXIMUM_CROWN_VERTICES], kept[MAXIMUM_CROWN_VERTICES];
	static float centers[MAXIMUM_CROWN_VERTICES][4];
	unsigned long triangle_count = strip ? crown->source_count - 2 : crown->source_count / 3;
	unsigned long minimum = 0xffff, maximum = 0, index, triangles = 0, clumps = 0, vertices = 0, written = 0;
	int vertex, vertex_count, other, component;
	float larger;
	const unsigned char *source;
	unsigned char *copies;
	WORD *indices, triangle[3];

	for (index = 0; index < crown->source_count; index++)
	{
		if (crown->source_indices[index] < minimum)
			minimum = crown->source_indices[index];
		if (crown->source_indices[index] > maximum)
			maximum = crown->source_indices[index];
	}
	/* (before anything can refuse it: what is no crown is known by them too) */
	for (index = 0; index < SAMPLES; index++)
	{
		crown->sample_vertices[index] = minimum + (maximum - minimum) * index / (SAMPLES - 1);
		memcpy(crown->samples[index],
			crown->source + crown->sample_vertices[index] * crown->stride + position_offset, sizeof(crown->samples[index]));
	}
	if (maximum - minimum >= MAXIMUM_CROWN_VERTICES)
		return;
	vertex_count = (int)(maximum - minimum + 1);
	source = crown->source + minimum * crown->stride;
	memset(used, 0, sizeof(used));
	for (index = 0; index < crown->source_count; index++)
		used[crown->source_indices[index] - minimum] = TRUE;
	/* the clumps: vertices at one place are one */
	for (vertex = 0; vertex < vertex_count; vertex++)
	{
		parents[vertex] = (unsigned short)vertex;
		for (other = 0; used[vertex] && other < vertex; other++)
		{
			if (used[other] && !memcmp(source + vertex * crown->stride + position_offset,
				source + other * crown->stride + position_offset, 3 * sizeof(float)))
			{
				clump_join(parents, vertex, other);
				break;
			}
		}
	}
	for (index = 0; index < triangle_count; index++)
	{
		if (!triangle_get(crown->source_indices, index, strip, triangle))
			continue;
		clump_join(parents, triangle[0] - (int)minimum, triangle[1] - (int)minimum);
		clump_join(parents, triangle[0] - (int)minimum, triangle[2] - (int)minimum);
		triangles++;
	}
	memset(centers, 0, sizeof(centers));
	for (vertex = 0; vertex < vertex_count; vertex++)
	{
		int clump = clump_find(parents, vertex);
		float position[3];

		if (!used[vertex])
			continue;
		/* (a clump's number is its first vertex) */
		if (clump == vertex)
			kept[vertex] = clumps++ % crown->divisor == 0;
		memcpy(position, source + vertex * crown->stride + position_offset, sizeof(position));
		for (component = 0; component < 3; component++)
			centers[clump][component] += position[component];
		centers[clump][3] += 1.0f;
		if (kept[clump])
			vertices++;
	}
	if (clumps < MINIMUM_CLUMPS || triangles > clumps * MAXIMUM_CLUMP_TRIANGLES)
		return;
	copies = malloc(vertices * crown->stride);
	indices = malloc(triangles * 3 * sizeof(*indices));
	if (!copies || !indices)
	{
		free(copies);
		free(indices);
		return;
	}
	/* (a little less than would cover the same: clumps hide each other) */
	larger = 0.92f * (float)sqrt((double)crown->divisor);
	vertices = 0;
	for (vertex = 0; vertex < vertex_count; vertex++)
	{
		int clump = clump_find(parents, vertex);
		unsigned char *copy = copies + vertices * crown->stride;
		float position[3];

		if (!used[vertex] || !kept[clump])
			continue;
		memcpy(copy, source + vertex * crown->stride, crown->stride);
		memcpy(position, copy + position_offset, sizeof(position));
		for (component = 0; component < 3; component++)
		{
			float center = centers[clump][component] / centers[clump][3];

			position[component] = center + (position[component] - center) * larger;
		}
		memcpy(copy + position_offset, position, sizeof(position));
		places[vertex] = (unsigned short)vertices++;
	}
	for (index = 0; index < triangle_count; index++)
	{
		if (!triangle_get(crown->source_indices, index, strip, triangle) ||
			!kept[clump_find(parents, triangle[0] - (int)minimum)])
		{
			continue;
		}
		for (component = 0; component < 3; component++)
			indices[written++] = places[triangle[component] - minimum];
	}
	crown->crown.vertices = copies;
	crown->crown.vertex_count = vertices;
	crown->crown.indices = indices;
	crown->crown.index_count = written;
}

/* ---------- public code */

const struct retro_crown *retro_crown_find(const unsigned char *source, unsigned long stride,
	unsigned long position_offset, const WORD *indices, unsigned long index_count, BOOL strip, float pixels)
{
	unsigned long divisor = pixels < 70.0f ? 4 : pixels < 130.0f ? 3 : 2, hash, index;
	struct crown *crown;

	/* (sixteen clumps are at least so many) */
	if (pixels <= 0.0f || pixels > 260.0f || index_count < 48)
		return NULL;
	hash = ((unsigned long)source >> 4 ^ (unsigned long)indices >> 1) * 31 + index_count + divisor;
	hash = (hash ^ hash >> 9) % CROWN_BUCKETS;
	for (crown = crown_buckets[hash]; crown; crown = crown->next)
	{
		if (crown->source == source && crown->source_indices == indices && crown->source_count == index_count &&
			crown->stride == stride && crown->divisor == divisor)
		{
			break;
		}
	}
	if (crown)
	{
		for (index = 0; index < SAMPLES; index++)
			if (memcmp(crown->samples[index], source + crown->sample_vertices[index] * stride + position_offset,
				sizeof(crown->samples[index])))
			{
				break;
			}
		if (index == SAMPLES)
			return crown->crown.index_count ? &crown->crown : NULL;
		/* (another map's) */
		free((void *)crown->crown.vertices);
		free((void *)crown->crown.indices);
	}
	else
	{
		if (crown_count >= MAXIMUM_CROWNS)
			return NULL;
		crown = &crowns[crown_count++];
		crown->next = crown_buckets[hash];
		crown_buckets[hash] = crown;
		crown->source = source;
		crown->source_indices = indices;
		crown->source_count = index_count;
		crown->stride = stride;
		crown->divisor = divisor;
	}
	memset(&crown->crown, 0, sizeof(crown->crown));
	crown_build(crown, position_offset, strip);
	return crown->crown.index_count ? &crown->crown : NULL;
}
