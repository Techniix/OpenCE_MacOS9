/*
CONVERT_CE.C

A Halo Custom Edition map made a map of the Xbox's kind, on the player's own
computer, for the Mac to be spared the work and the memory.

The desktop builds read a Custom Edition map as it is and make it theirs each
time it loads (port/linux/game/custom_edition_cache.c). They have 23 MB for its
tags beside the game's own 22, and hundreds for its textures and geometry. A
Mac has neither. So here is done once what they do each time:

- the loader's checks and conversions are its own code, compiled in
  (cache_file_formats.c); the resource maps' tags join the map's;
- models' and levels' vertices are compressed, and lie in the tags and the
  levels' data, with the D3D buffers' descriptions that Xbox maps carry;
- bitmaps are swizzled and laid out as the Xbox wants them, their largest
  levels left out past a size, and masks that Halo PC keeps in other channels
  put in this build's order;
- sounds that are not Xbox ADPCM are made it (custom_edition_sounds.c).

The result is little-endian and linked to 0x40440000, as the map was. The
page then turns its numbers round as it does an Xbox map's (src/convert.js).
A few longs of the header, which the Xbox leaves empty, say what it is made
of (CONVERTED_*; custom_edition_converted.c reads them).

Everything read was checked by custom_edition_cache_load, or is checked here:
a map is untrusted input. Compiled to WebAssembly (build_wasm.py).
*/

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cache_file_formats.h"
#include "monocypher.h"

/* ---------- constants */

#define BASE CUSTOM_EDITION_TAG_CACHE_ADDRESS
#define ROOM CUSTOM_EDITION_TAG_CACHE_BYTES
#define NONE 0xffffffffUL
#define BITMAPS_AT 0x40000000UL
#define SOUNDS_AT 0x60000000UL

/* the header's longs that are this converter's */
#define CONVERTED_SIGNATURE 0x63654d63UL /* 'ceMc' */
#define CONVERTED_VERSION 1
#define CONVERTED_AT 0x70

/* as map_share.h and map_share_files.c have them */
#define HASH_PIECE 0x40000
#define HASH_BYTES 32
#define HASH_LABEL "OpenCE map 1"

enum { FILE_MAP, FILE_BITMAPS, FILE_SOUNDS, FILE_LOCALE, NUMBER_OF_FILES };

/* the largest file an Xbox map can be here (cache_files.c), and the nodes
the renderer skins at once (rasterizer.h) */
#define MAXIMUM_FILE 0x11600000UL
#define MAXIMUM_NODES 43

/* ---------- the page's side */

#ifdef __wasm__
#define IMPORT(name) __attribute__((import_module("page"), import_name(#name)))
#define EXPORT(name) __attribute__((export_name(#name)))
#else
#define IMPORT(name)
#define EXPORT(name)
#endif

IMPORT(read) int page_read(int file, uint32_t offset, uint32_t size, void *buffer);
IMPORT(write) void page_write(uint32_t offset, void const *data, uint32_t size);
/* where the pointers are in a structure bsp's data that is loaded to address:
their count, their places in room for so many */
IMPORT(pointers) uint32_t page_pointers(void const *data, uint32_t size, uint32_t address, uint32_t *places, uint32_t room);
/* parts in a thousand done */
IMPORT(progress) void page_progress(int part);

static char message[256];
static char notes[4096];

static int fail(char const *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(message, sizeof(message), format, arguments);
	va_end(arguments);
	return 1;
}

static void note(char const *format, ...)
{
	size_t used = strlen(notes);
	va_list arguments;

	if (used + 200 > sizeof(notes))
		return;
	va_start(arguments, format);
	vsnprintf(notes + used, sizeof(notes) - used, format, arguments);
	va_end(arguments);
	strcat(notes, "\n");
}

/* (custom_edition_sounds.c's; its reasons are in the notes already) */
void error(int priority, char const *format, ...)
{
	(void)priority;
	(void)format;
}

void custom_edition_cache_read(long tag_index, long offset, long size, void *buffer)
{
	(void)tag_index;
	(void)offset;
	memset(buffer, 0, (size_t)size);
}

unsigned char *custom_edition_sounds_encode(unsigned char const *data, long data_bytes, short compression,
	unsigned char big_endian, long channels, long rate, long encoded_rate, unsigned long *encoded_bytes);

/* ---------- the tags */

static uint8_t *tags;
static uint32_t used;
static struct cache_file_source sources[NUMBER_OF_FILES];
static uint32_t written;

static uint32_t get32(uint8_t const *at) { return at[0] | at[1] << 8 | at[2] << 16 | (uint32_t)at[3] << 24; }
static uint32_t get16(uint8_t const *at) { return at[0] | at[1] << 8; }
static float getf(uint8_t const *at) { float value; uint32_t bits = get32(at); memcpy(&value, &bits, 4); return value; }
static void put32(uint8_t *at, uint32_t value) { at[0] = value; at[1] = value >> 8; at[2] = value >> 16; at[3] = value >> 24; }
static void put16(uint8_t *at, uint32_t value) { at[0] = value; at[1] = value >> 8; }

static int source_read(void *context, uint32_t offset, uint32_t size, void *buffer)
{
	return !size || page_read((int)(intptr_t)context, offset, size, buffer);
}

/* a file by its place in the loader's one space */
static int combined_read(uint32_t offset, uint32_t size, void *buffer)
{
	int file = offset >= SOUNDS_AT ? FILE_SOUNDS : offset >= BITMAPS_AT ? FILE_BITMAPS : FILE_MAP;
	uint32_t at = offset - (file == FILE_SOUNDS ? SOUNDS_AT : file == FILE_BITMAPS ? BITMAPS_AT : 0);

	return at <= sources[file].size && size <= sources[file].size - at && source_read(sources[file].context, at, size, buffer);
}

/* the elements of a block, all of them in the tags, or NULL */
static uint8_t *block(uint8_t const *at, uint32_t element, uint32_t *count)
{
	uint32_t address = get32(at + 4) - BASE;

	*count = get32(at);
	if (!*count || *count > ROOM / element || address >= used || *count * element > used - address)
	{
		*count = 0;
		return NULL;
	}
	return tags + address;
}

static uint8_t *tag_table(uint32_t *count)
{
	uint32_t address = get32(tags) - BASE;

	*count = get32(tags + 12);
	return address < used && *count <= (used - address) / 32 ? tags + address : (*count = 0, NULL);
}

/* the next tag of a group after *index, and its definition */
static uint8_t *tag_next(uint32_t group, uint32_t size, int32_t *index)
{
	return custom_edition_cache_tag_next(tags, used, group, size, index);
}

static uint32_t tag_handle(int32_t index)
{
	uint32_t count;
	uint8_t *table = tag_table(&count);

	return table && (uint32_t)index < count ? get32(table + index * 32 + 12) : NONE;
}

static char const *tag_name(int32_t index)
{
	char const *name = custom_edition_cache_tag_name(tags, used, index), *last = strrchr(name, '\\');

	return last ? last + 1 : name;
}

/* ---------- vertices (rasterizer_geometry.c) */

static uint32_t compress_component(float value, int bits)
{
	int largest = (1 << (bits - 1)) - 1, whole;

	value = value < -1.0f ? -1.0f : value > 1.0f ? 1.0f : value;
	whole = (int)floorf(value * ((float)(1 << bits) - 1.0f) * 0.5f);
	return (uint32_t)(whole > largest ? largest : whole) & ((1u << bits) - 1);
}

static uint32_t compress_vector(uint8_t const *at)
{
	return compress_component(getf(at), 11) | compress_component(getf(at + 4), 11) << 11 |
		compress_component(getf(at + 8), 10) << 22;
}

static uint32_t compress_short(float value)
{
	value = value < -1.0f ? -1.0f : value > 1.0f ? 1.0f : value;
	return (uint32_t)(int)floorf(value * 65535.0f * 0.5f) & 0xffff;
}

/* a vector the game's own can be made of */
static int finite_vertex(uint8_t const *at, int floats)
{
	for (; floats--; at += 4)
		if ((get32(at) & 0x7f800000) == 0x7f800000)
			return 0;
	return 1;
}

/* ---------- models */

#define MODEL_GROUP 0x6d6f6432UL /* mod2 */

struct models
{
	uint8_t *data;
	uint32_t data_bytes, strips_at;
	uint32_t parts, vertices, indices;
	/* where they go: the vertices, the two kinds of buffers, the strips */
	uint32_t vertex_at, vertex_buffer_at, index_buffer_at, strip_at;
};

/* whether a part's strip and vertices are in the model data and name what is
there */
static int part_sound(struct models const *models, uint8_t const *part, uint32_t nodes, int local, uint32_t shaders)
{
	uint32_t triangles = get32(part + 0x48), strip = get32(part + 0x4c), vertices = get32(part + 0x58);
	uint32_t at = get32(part + 0x64), index, limit = local ? part[0x6b] : nodes;

	if (get16(part + 4) >= shaders || triangles > 0x100000 || vertices > 0xffff ||
		strip > models->data_bytes - models->strips_at || (triangles + 2) * 2 > models->data_bytes - models->strips_at - strip ||
		at > models->data_bytes || vertices * 68 > models->data_bytes - at || limit > (local ? 22 : MAXIMUM_NODES))
	{
		return 0;
	}
	for (index = 0; local && index < limit; index++)
		if (part[0x6c + index] >= nodes)
			return 0;
	for (index = 0; index < triangles + 2; index++)
		if (get16(models->data + models->strips_at + strip + index * 2) >= vertices)
			return 0;
	for (index = 0; index < vertices; index++)
	{
		uint8_t const *vertex = models->data + at + index * 68;

		if (get16(vertex + 56) >= limit || !finite_vertex(vertex, 14))
			return 0;
	}
	return 1;
}

/* every part of every model: counted, or made this build's */
static int models_walk(struct models *models, int make)
{
	int32_t tag = -1;
	uint8_t *model;

	while ((model = tag_next(MODEL_GROUP, 0xe8, &tag)) != NULL)
	{
		uint32_t nodes, shaders, geometry_count, geometry, flags = get32(model);
		int local = (flags & 2) != 0, dropped = 0;
		uint8_t *geometries;

		block(model + 0xb8, 0x9c, &nodes);
		block(model + 0xdc, 0x20, &shaders);
		geometries = block(model + 0xd0, 0x30, &geometry_count);
		for (geometry = 0; geometry < geometry_count; geometry++)
		{
			uint32_t part_count, part, kept = 0;
			uint8_t *parts = block(geometries + geometry * 0x30 + 0x24, 0x84, &part_count);

			for (part = 0; part < part_count; part++)
			{
				uint8_t from[0x84], *to = parts + kept * 0x68;
				uint32_t index, triangles, vertices, buffer;

				memcpy(from, parts + part * 0x84, sizeof(from));
				/* (a shader past the model's: its last, as the desktop's) */
				if (shaders && get16(from + 4) >= shaders)
					put16(from + 4, shaders - 1);
				if (nodes > MAXIMUM_NODES || !part_sound(models, from, nodes, local, shaders))
				{
					dropped++;
					continue;
				}
				triangles = get32(from + 0x48);
				vertices = get32(from + 0x58);
				if (make)
				{
					uint8_t const *source = models->data + get32(from + 0x64);

					for (index = 0; index < vertices; index++, source += 68)
					{
						uint8_t *vertex = tags + models->vertex_at + (models->vertices + index) * 32;
						uint32_t first = get16(source + 56), second = get16(source + 58);

						/* (one moved by its first node alone may name any
						other: a rock of one node does) */
						if (second >= (local ? from[0x6b] : nodes))
							second = first;
						memcpy(vertex, source, 12);
						put32(vertex + 12, compress_vector(source + 12));
						put32(vertex + 16, compress_vector(source + 24));
						put32(vertex + 20, compress_vector(source + 36));
						put16(vertex + 24, compress_short(getf(source + 48)));
						put16(vertex + 26, compress_short(getf(source + 52)));
						vertex[28] = (uint8_t)((local ? from[0x6c + first] : first) * 3);
						vertex[29] = (uint8_t)((local ? from[0x6c + second] : second) * 3);
						put16(vertex + 30, compress_short(getf(source + 60)));
					}
					memcpy(tags + models->strip_at + models->indices * 2, models->data + models->strips_at + get32(from + 0x4c),
						(triangles + 2) * 2);
					if (local)
						for (index = 8; index <= 10; index += 2)
							if (get16(from + index) < from[0x6b])
								put16(from + index, from[0x6c + get16(from + index)]);
					put32(from, get32(from) & ~2u);
					memset(from + 0x20, 0, 0x68 - 0x20);
					buffer = models->index_buffer_at + models->parts * 12;
					put32(tags + buffer + 4, BASE + models->strip_at + models->indices * 2);
					put16(from + 0x44, 1);
					put32(from + 0x48, triangles);
					put32(from + 0x4c, BASE + models->strip_at + models->indices * 2);
					put32(from + 0x50, BASE + buffer);
					buffer = models->vertex_buffer_at + models->parts * 12;
					put32(tags + buffer + 4, BASE + models->vertex_at + models->vertices * 32);
					put16(from + 0x54, 5);
					put32(from + 0x58, vertices);
					put32(from + 0x64, BASE + buffer);
					/* (the parts are shorter: none is written over one not
					read yet) */
					memcpy(to, from, 0x68);
				}
				kept++;
				models->parts++;
				models->vertices += vertices;
				models->indices += triangles + 2;
			}
			if (make && parts)
			{
				put32(geometries + geometry * 0x30 + 0x24, kept);
				if (kept < part_count)
					memset(parts + kept * 0x68, 0, part_count * 0x84 - kept * 0x68);
			}
		}
		if (make)
			put32(model, flags & ~2u);
		else if (dropped)
			note(nodes > MAXIMUM_NODES ? "The model \"%s\" has too many bones to be drawn." :
				"%2$d parts of the model \"%1$s\" are damaged and left out.", tag_name(tag), dropped);
	}
	return 1;
}

static int models_convert(struct custom_edition_load_report const *report, uint32_t limit)
{
	struct models models = { 0 };
	uint32_t needed;

	models.data_bytes = report->model_data_bytes;
	models.strips_at = report->model_index_data_offset;
	if (models.data_bytes)
	{
		models.data = malloc(models.data_bytes);
		if (!models.data || models.strips_at > models.data_bytes ||
			!combined_read(report->model_data_offset, models.data_bytes, models.data))
		{
			return fail("the models of the map could not be read");
		}
	}
	models_walk(&models, 0);
	needed = models.vertices * 32 + models.parts * 24 + models.indices * 2 + 64;
	used = (used + 15) & ~15u;
	if (used + needed > limit)
	{
		return fail("the map is too large for a Mac: its tags and models alone take %u MB of 23",
			(unsigned)((used + needed + (1 << 19)) >> 20));
	}
	memset(tags + used, 0, needed);
	models.vertex_buffer_at = used;
	models.index_buffer_at = used + models.parts * 12;
	models.vertex_at = (models.index_buffer_at + models.parts * 12 + 15) & ~15u;
	models.strip_at = models.vertex_at + models.vertices * 32;
	used += needed;
	put32(tags + 0x10, models.parts);
	put32(tags + 0x14, BASE + models.vertex_buffer_at);
	put32(tags + 0x18, models.parts);
	put32(tags + 0x1c, BASE + models.index_buffer_at);
	put32(tags + 0x20, 0x74616773);
	models.parts = models.vertices = models.indices = 0;
	models_walk(&models, 1);
	custom_edition_cache_tags_regroup(tags, used, MODEL_GROUP, 0x6d6f6465);
	free(models.data);
	return 0;
}

/* ---------- levels */

/* bytes of a level that are no longer used */
struct unused { uint32_t start, size; };

static uint32_t moved_by(struct unused const *unused, uint32_t count, uint32_t offset)
{
	uint32_t by = 0;

	for (; count && unused->start < offset; count--, unused++)
		by += unused->size;
	return by;
}

static int unused_order(void const *a, void const *b)
{
	uint32_t first = ((struct unused const *)a)->start, second = ((struct unused const *)b)->start;

	return first < second ? -1 : first > second;
}

/* a level's data: each material's vertices compressed, what that leaves
empty taken out, and before it a header with the D3D buffers of its
materials, all of it at the end of the tag cache. reference is the
scenario's */
static int level_convert(uint8_t *reference)
{
	uint32_t offset = get32(reference), size = get32(reference + 4), address = get32(reference + 8);
	uint32_t structure, lightmaps, first, lightmap, count = 0, more, seen = 0, place, new_size, base, index;
	uint32_t *places, place_count, unused_count = 0;
	struct unused *unused;
	uint8_t *data, *header;

	if (size < 0x18 || size > ROOM || address < BASE || address - BASE > ROOM - size)
		return fail("a level of the map is damaged");
	data = malloc(size);
	if (!data || !combined_read(offset, size, data))
		return fail("a level of the map could not be read");
#define INSIDE(pointer, bytes) ((pointer) >= address && (pointer) - address <= size && (bytes) <= size - ((pointer) - address))
#define AT(pointer) (data + ((pointer) - address))
	structure = get32(data);
	if (!INSIDE(structure, 0x288))
		return fail("a level of the map is damaged");
	lightmaps = get32(AT(structure) + 0x104);
	first = get32(AT(structure) + 0x108);
	if (lightmaps > size / 0x20 || (lightmaps && !INSIDE(first, lightmaps * 0x20)))
		return fail("a level's lightmaps are damaged");
	for (lightmap = 0; lightmap < lightmaps; lightmap++)
	{
		uint32_t materials = get32(AT(first) + lightmap * 0x20 + 0x14);

		if (materials > size / 0x100 || (materials && !INSIDE(get32(AT(first) + lightmap * 0x20 + 0x18), materials * 0x100)))
			return fail("a level's materials are damaged");
		count += materials;
	}
	if (count > size / 0x100)
		return fail("a level's materials are damaged");
	/* (its pointers are found before anything of it changes) */
	places = malloc(size);
	unused = malloc((count + 1) * sizeof(*unused));
	if (!places || !unused)
		return fail("out of memory");
	place_count = page_pointers(data, size, address, places, size / 4);
	for (lightmap = 0; lightmap < lightmaps; lightmap++)
	{
		uint8_t *element = AT(first) + lightmap * 0x20;
		uint32_t materials = get32(element + 0x14), start = get32(element + 0x18), material;

		for (material = 0; material < materials; material++)
		{
			uint8_t *it = AT(start) + material * 0x100, *source, *target;
			uint32_t vertices = get32(it + 0xb4), lit = get32(it + 0xc8), pointer = get32(it + 0xd8 + 12), end;

			if (vertices > 0xffff || lit > 0xffff || !INSIDE(pointer, vertices * 56 + lit * 20))
				return fail("a level's vertices are damaged");
			/* (in place: what is written never passes what is read) */
			source = target = AT(pointer);
			for (index = 0; index < vertices; index++, source += 56, target += 32)
			{
				uint32_t normal = compress_vector(source + 12), binormal = compress_vector(source + 24);
				uint32_t tangent = compress_vector(source + 36);

				memmove(target, source, 12);
				memmove(target + 24, source + 48, 8);
				put32(target + 12, normal);
				put32(target + 16, binormal);
				put32(target + 20, tangent);
			}
			for (index = 0; index < lit; index++, source += 20, target += 8)
			{
				uint32_t light = compress_vector(source);
				uint32_t u = compress_short(getf(source + 12)), v = compress_short(getf(source + 16));

				put32(target, light);
				put16(target + 4, u);
				put16(target + 6, v);
			}
			memset(target, 0, (size_t)(source - target));
			/* (what is left out is of whole sixteens, that all else stays
			as aligned as it was) */
			place = ((uint32_t)(target - data) + 15) & ~15u;
			end = (uint32_t)(source - data) & ~15u;
			if (place_count && end > place)
				unused[unused_count++] = (struct unused){ place, end - place };
			memset(it + 0xb0, 0, 0x28);
			put16(it + 0xb0, 1);
			put32(it + 0xb4, vertices);
			put16(it + 0xc4, 3);
			put32(it + 0xc8, lit);
			put32(it + 0xd8, 0);
			put32(it + 0xec, vertices * 32 + lit * 8);
			put32(it + 0xec + 12, pointer);
		}
	}
	qsort(unused, unused_count, sizeof(*unused), unused_order);
	for (index = 1; index < unused_count; index++)
		if (unused[index].start < unused[index - 1].start + unused[index - 1].size)
			return fail("a level's vertices are damaged");
	more = (0x18 + count * 24 + 31) & ~31u;
	new_size = size - moved_by(unused, unused_count, size);
	base = address;
	if (place_count)
		base = ((BASE + ROOM - new_size - more) & ~31u) + more;
	if (base - more < BASE || base - more - BASE < used)
	{
		return fail("the map is too large for a Mac: its tags and models take %u MB and a level %u MB, of 23",
			(unsigned)((used + (1 << 19)) >> 20), (unsigned)((new_size + more + (1 << 19)) >> 20));
	}
#define MOVED(pointer) (base + ((pointer) - address) - moved_by(unused, unused_count, (pointer) - address))
	header = calloc(1, more);
	if (!header)
		return fail("out of memory");
	put32(header, MOVED(structure));
	put32(header + 4, count);
	put32(header + 8, count ? base - more + 0x18 : 0);
	put32(header + 12, count);
	put32(header + 16, count ? base - more + 0x18 + count * 12 : 0);
	put32(header + 0x14, 0x73627370);
	for (lightmap = 0; lightmap < lightmaps; lightmap++)
	{
		uint8_t *element = AT(first) + lightmap * 0x20;
		uint32_t materials = get32(element + 0x14), start = get32(element + 0x18), material;

		for (material = 0; material < materials; material++, seen++)
		{
			uint8_t *it = AT(start) + material * 0x100;
			uint32_t pointer = MOVED(get32(it + 0xec + 12));

			put32(header + 0x18 + seen * 12 + 4, pointer);
			put32(header + 0x18 + (count + seen) * 12 + 4, pointer + get32(it + 0xb4) * 32);
			put32(it + 0xc0, base - more + 0x18 + seen * 12);
			put32(it + 0xd4, get32(it + 0xc8) ? base - more + 0x18 + (count + seen) * 12 : 0);
			if (!place_count)
				put32(it + 0xec + 12, pointer);
		}
	}
	/* (the materials' vertices' own pointers are among the places) */
	for (index = 0; index < place_count; index++)
	{
		uint32_t value;

		if (places[index] > size - 4)
			continue;
		value = get32(data + places[index]);
		if (INSIDE(value, 0) && value)
			put32(data + places[index], MOVED(value));
	}
	/* (the old header is no longer one) */
	memset(data, 0, 0x18);
	for (index = 0; index < unused_count; index++)
	{
		uint32_t from = unused[index].start + unused[index].size, to = from - moved_by(unused, unused_count, from);

		memmove(data + to, data + from, (index + 1 < unused_count ? unused[index + 1].start : size) - from);
	}
	page_write(written, header, more);
	page_write(written + more, data, new_size);
	free(header);
	free(places);
	free(unused);
	free(data);
	put32(reference, written);
	put32(reference + 4, new_size + more);
	put32(reference + 8, base - more);
	written = (written + new_size + more + 0x7ff) & ~0x7ffu;
	return 0;
}

/* ---------- bitmaps */

enum { A8, Y8, AY8, A8Y8, R5G6B5 = 6, A1R5G5B5 = 8, A4R4G4B4, X8R8G8B8, A8R8G8B8, DXT1 = 14, DXT3, DXT5, P8 };
enum { POWER_OF_TWO = 1, COMPRESSED = 2, PALETTIZED = 4, SWIZZLED = 8, LINEAR = 16, CACHED = 128 };

struct picture
{
	int width, height, depth, type, format, flags, mipmaps;
};

static int pixel_bits(int format)
{
	switch (format)
	{
	case A8: case Y8: case AY8: case DXT3: case DXT5: case P8: return 8;
	case A8Y8: case R5G6B5: case A1R5G5B5: case A4R4G4B4: return 16;
	case X8R8G8B8: case A8R8G8B8: return 32;
	case DXT1: return 4;
	}
	return 0;
}

#define LEVEL_SIDE(side, level) ((side) >> (level) ? (side) >> (level) : 1)

/* one level's bytes, of one face */
static uint32_t level_bytes(struct picture const *picture, int level)
{
	uint32_t width = LEVEL_SIDE(picture->width, level), height = LEVEL_SIDE(picture->height, level);
	uint32_t depth = LEVEL_SIDE(picture->depth, level);

	if (picture->flags & COMPRESSED)
	{
		width = width < 4 ? 4 : (width + 3) & ~3u;
		height = height < 4 ? 4 : (height + 3) & ~3u;
	}
	return width * height * depth * pixel_bits(picture->format) / 8;
}

/* the last level the hardware is given (rasterizer_xbox_bitmap_get_max_mipmap_count) */
static int last_level(struct picture const *picture)
{
	int side = picture->width > picture->height ? picture->width : picture->height, levels = 0;

	if (!(picture->flags & POWER_OF_TWO) || (picture->flags & LINEAR))
		return 0;
	if (picture->flags & COMPRESSED)
		side /= 4;
	if (picture->depth > side)
		side = picture->depth;
	while (side > 1)
		side >>= 1, levels++;
	return levels < picture->mipmaps ? levels : picture->mipmaps;
}

/* ---------- masks in another order */

enum { ORDER_XBOX, ORDER_MULTIPURPOSE, ORDER_METER };

static void color565(uint32_t value, uint8_t *out)
{
	out[2] = (uint8_t)((value >> 11 & 31) * 255 / 31);
	out[1] = (uint8_t)((value >> 5 & 63) * 255 / 63);
	out[0] = (uint8_t)((value & 31) * 255 / 31);
	out[3] = 255;
}

/* a block of DXT as 16 pixels, blue first */
static void block_read(uint8_t const *in, int format, uint8_t out[16][4])
{
	uint8_t const *colors = in + (format == DXT1 ? 0 : 8);
	uint32_t first = get16(colors), second = get16(colors + 2), bits = get32(colors + 4);
	uint8_t palette[4][4];
	int index, part;

	color565(first, palette[0]);
	color565(second, palette[1]);
	for (part = 0; part < 4; part++)
	{
		int a = palette[0][part], b = palette[1][part];

		if (first > second || format != DXT1)
			palette[2][part] = (uint8_t)((2 * a + b) / 3), palette[3][part] = (uint8_t)((a + 2 * b) / 3);
		else
			palette[2][part] = (uint8_t)((a + b) / 2), palette[3][part] = 0;
	}
	for (index = 0; index < 16; index++)
		memcpy(out[index], palette[bits >> (index * 2) & 3], 4);
	if (format == DXT3)
	{
		for (index = 0; index < 16; index++)
			out[index][3] = (uint8_t)((in[index / 2] >> (index & 1) * 4 & 15) * 17);
	}
	else if (format == DXT5)
	{
		int alphas[8], places = 0;
		uint64_t which = (uint64_t)get32(in + 2) | (uint64_t)get16(in + 6) << 32;

		alphas[0] = in[0];
		alphas[1] = in[1];
		for (index = 2; index < 8; index++)
			alphas[index] = in[0] > in[1] ? ((8 - index) * in[0] + (index - 1) * in[1]) / 7 :
				index < 6 ? ((6 - index) * in[0] + (index - 1) * in[1]) / 5 : index == 6 ? 0 : 255;
		for (index = 0; index < 16; index++, places += 3)
			out[index][3] = (uint8_t)alphas[which >> places & 7];
	}
}

/* 16 pixels as a block of DXT5: between the ends of the box they fill */
static void block_write(uint8_t in[16][4], uint8_t *out)
{
	int low[4] = { 255, 255, 255, 255 }, high[4] = { 0 }, index, part, ends[2], length = 0;
	uint32_t bits = 0;
	uint64_t alphas = 0;
	uint8_t from[4], to[4];

	for (index = 0; index < 16; index++)
		for (part = 0; part < 4; part++)
		{
			if (in[index][part] < low[part])
				low[part] = in[index][part];
			if (in[index][part] > high[part])
				high[part] = in[index][part];
		}
	/* (a channel that falls where the widest one rises runs the other way) */
	{
		int widest = 0, center[3], along[3] = { 0 };

		for (part = 0; part < 3; part++)
		{
			center[part] = (low[part] + high[part]) / 2;
			if (high[part] - low[part] > high[widest] - low[widest])
				widest = part;
		}
		for (index = 0; index < 16; index++)
			for (part = 0; part < 3; part++)
				along[part] += (in[index][part] - center[part]) * (in[index][widest] - center[widest]);
		for (part = 0; part < 3; part++)
			if (along[part] < 0)
			{
				int swap = low[part];

				low[part] = high[part];
				high[part] = swap;
			}
	}
	ends[0] = (high[2] * 31 + 127) / 255 << 11 | (high[1] * 63 + 127) / 255 << 5 | (high[0] * 31 + 127) / 255;
	ends[1] = (low[2] * 31 + 127) / 255 << 11 | (low[1] * 63 + 127) / 255 << 5 | (low[0] * 31 + 127) / 255;
	color565((uint32_t)ends[0], from);
	color565((uint32_t)ends[1], to);
	for (part = 0; part < 3; part++)
		length += (to[part] - from[part]) * (to[part] - from[part]);
	for (index = 0; index < 16; index++)
	{
		static const uint8_t steps[4] = { 0, 2, 3, 1 };
		int along = 0, step;

		for (part = 0; part < 3; part++)
			along += (in[index][part] - from[part]) * (to[part] - from[part]);
		step = length ? (along * 6 + length) / (2 * length) : 0;
		bits |= (uint32_t)steps[step < 0 ? 0 : step > 3 ? 3 : step] << (index * 2);
		step = high[3] > low[3] ? ((high[3] - in[index][3]) * 14 + (high[3] - low[3])) / (2 * (high[3] - low[3])) : 0;
		alphas |= (uint64_t)(step == 0 ? 0 : step >= 7 ? 1 : step + 1) << (index * 3);
	}
	out[0] = (uint8_t)high[3];
	out[1] = (uint8_t)low[3];
	for (index = 0; index < 6; index++)
		out[2 + index] = (uint8_t)(alphas >> (index * 8));
	put16(out + 8, (uint32_t)ends[0]);
	put16(out + 10, (uint32_t)ends[1]);
	put32(out + 12, bits);
}

/* a pixel (blue, green, red, alpha) from Halo PC's order to this build's
(enum custom_edition_channel_order, cache_file_formats.h) */
static void pixel_reorder(uint8_t *pixel, int order)
{
	uint8_t blue = pixel[0], green = pixel[1], red = pixel[2], alpha = pixel[3];

	if (order == ORDER_MULTIPURPOSE)
	{
		/* detail, light, shine and color change from red, green, blue and
		alpha, to alpha, green, red and blue */
		pixel[3] = red;
		pixel[2] = blue;
		pixel[0] = alpha;
	}
	else
	{
		/* a meter's shape from color, and what it fills in from alpha: the
		other way round */
		uint8_t shape = red > green ? red : green;

		pixel[3] = shape > blue ? shape : blue;
		pixel[0] = pixel[1] = pixel[2] = alpha;
	}
}

/* the pixels in this build's order: DXT is DXT5 after, which has room for
four channels. NULL when the format has not four of them to put in order */
static uint8_t *picture_reorder(struct picture *picture, uint8_t *pixels, uint32_t size, uint32_t *new_size, int order)
{
	uint32_t at, step = picture->format == DXT1 ? 8 : 16;
	uint8_t *out;
	int index;

	if (picture->format == A8R8G8B8 || picture->format == X8R8G8B8)
	{
		for (at = 0; at + 4 <= size; at += 4)
		{
			if (picture->format == X8R8G8B8)
				pixels[at + 3] = 255;
			pixel_reorder(pixels + at, order);
		}
		picture->format = A8R8G8B8;
		*new_size = size;
		return pixels;
	}
	if (picture->format < DXT1 || picture->format > DXT5)
		return NULL;
	out = malloc(size / step * 16 + 16);
	if (!out)
		return NULL;
	for (at = 0; at < size / step; at++)
	{
		uint8_t colors[16][4];

		block_read(pixels + at * step, picture->format, colors);
		for (index = 0; index < 16; index++)
			pixel_reorder(colors[index], order);
		block_write(colors, out + at * 16);
	}
	free(pixels);
	picture->format = DXT5;
	*new_size = size / step * 16;
	return out;
}

/* ---------- which are */

struct reorder { uint32_t handle; int bitmap; uint8_t order, otherwise; };
static struct reorder *reorders;
static uint32_t reorder_count, reorder_room;

static void reorder_mark(uint32_t handle, int bitmap, int order)
{
	uint32_t index;

	for (index = 0; index < reorder_count; index++)
		if (reorders[index].handle == handle && reorders[index].bitmap == bitmap)
		{
			reorders[index].otherwise |= reorders[index].order != order;
			return;
		}
	if (order == ORDER_XBOX)
		return;
	if (reorder_count == reorder_room)
	{
		struct reorder *more = realloc(reorders, (reorder_room = reorder_room * 2 + 64) * sizeof(*more));

		if (!more)
			return;
		reorders = more;
	}
	reorders[reorder_count++] = (struct reorder){ handle, bitmap, (uint8_t)order, 0 };
}

/* the bitmaps a sequence draws, or all the tag's (custom_edition_bitmaps.c) */
static void sequence_mark(uint8_t const *reference, int sequence, int order)
{
	uint32_t handle = get32(reference + 12), sequences, bitmaps, sprites, index;
	uint8_t *group = custom_edition_cache_tag_get(tags, used, handle, 0x6269746d, 0x6c), *list, *sprite;

	if (!group)
		return;
	list = block(group + 0x54, 0x40, &sequences);
	block(group + 0x60, 0x30, &bitmaps);
	if (sequence >= 0 && (uint32_t)sequence < sequences)
	{
		uint32_t first = get16(list + sequence * 0x40 + 0x20), count = get16(list + sequence * 0x40 + 0x22);

		sprite = block(list + sequence * 0x40 + 0x34, 0x20, &sprites);
		if (count && count < 0x8000)
		{
			for (index = 0; index < count; index++)
				reorder_mark(handle, (int)(first + index), order);
			return;
		}
		if (sprites)
		{
			for (index = 0; index < sprites; index++)
				reorder_mark(handle, (int)get16(sprite + index * 0x20), order);
			return;
		}
	}
	for (index = 0; index < bitmaps; index++)
		reorder_mark(handle, (int)index, order);
}

/* (a static's and a meter's bitmap and sequence, from their placement) */
#define STATIC_MARK(at) sequence_mark((at) + 0x24, (int16_t)get16((at) + 0x54), ORDER_XBOX)
#define METER_MARK(at) sequence_mark((at) + 0x24, (int16_t)get16((at) + 0x46), ORDER_METER)

static void reorders_find(void)
{
	int32_t tag = -1;
	uint8_t *it, *list;
	uint32_t count, index;

	while ((it = tag_next(0x736f736f, 0x1b8, &tag)) != NULL)
		sequence_mark(it + 0xbc, -1, ORDER_MULTIPURPOSE);
	for (tag = -1; (it = tag_next(0x756e6869, 0x56c, &tag)) != NULL;)
	{
		METER_MARK(it + 0xf4);
		METER_MARK(it + 0x1e4);
		list = block(it + 0x3cc, 0x144, &count);
		for (index = 0; index < count; index++)
			METER_MARK(list + index * 0x144 + 0x7c);
	}
	for (tag = -1; (it = tag_next(0x77706869, 0x17c, &tag)) != NULL;)
	{
		list = block(it + 0x6c, 0xb4, &count);
		for (index = 0; index < count; index++)
			METER_MARK(list + index * 0xb4 + 0x24);
	}
	/* and what is drawn as it is */
	for (tag = -1; (it = tag_next(0x736f736f, 0x1b8, &tag)) != NULL;)
	{
		sequence_mark(it + 0xa4, -1, ORDER_XBOX);
		sequence_mark(it + 0xdc, -1, ORDER_XBOX);
		sequence_mark(it + 0x164, -1, ORDER_XBOX);
	}
	for (tag = -1; (it = tag_next(0x756e6869, 0x56c, &tag)) != NULL;)
	{
		STATIC_MARK(it + 0x24);
		STATIC_MARK(it + 0x8c);
		STATIC_MARK(it + 0x17c);
		STATIC_MARK(it + 0x26c);
		STATIC_MARK(it + 0x2d4);
	}
	for (tag = -1; (it = tag_next(0x77706869, 0x17c, &tag)) != NULL;)
	{
		list = block(it + 0x60, 0xb4, &count);
		for (index = 0; index < count; index++)
			STATIC_MARK(list + index * 0xb4 + 0x24);
	}
}

/* ---------- as the Xbox lays them out (rasterizer_swizzle.c) */

static void swizzle(uint8_t const *in, uint8_t *out, uint32_t width, uint32_t height, uint32_t depth, uint32_t bytes)
{
	uint32_t masks[3] = { 0 }, sides[3] = { width, height, depth }, bit = 1, size, axis, x, y, z, u, v = 0, w = 0;

	for (size = 1; size < width || size < height || size < depth; size <<= 1)
		for (axis = 0; axis < 3; axis++)
			if (size < sides[axis])
				masks[axis] |= bit, bit <<= 1;
	for (z = 0; z < depth; z++, w = (w - masks[2]) & masks[2])
		for (y = 0, v = 0; y < height; y++, v = (v - masks[1]) & masks[1])
			for (x = 0, u = 0; x < width; x++, u = (u - masks[0]) & masks[0], in += bytes)
				memcpy(out + (u | v | w) * bytes, in, bytes);
}

struct pixels_kept { uint32_t source, format, at, size, levels; };

/* a bitmap the game could not draw, one gray pixel in its place */
static int bitmap_blank(uint8_t *data, char const *problem, char const *name)
{
	uint8_t pixel[128] = { 128, 128, 128, 255 };

	note("The picture \"%s\" %s, and is gray.", name, problem);
	put16(data + 4, 1);
	put16(data + 6, 1);
	put16(data + 8, 1);
	put16(data + 10, 0);
	put16(data + 12, A8R8G8B8);
	put16(data + 14, POWER_OF_TWO | SWIZZLED | CACHED);
	put32(data + 16, 0);
	put16(data + 20, 0);
	put32(data + 0x18, written);
	put32(data + 0x1c, sizeof(pixel));
	page_write(written, pixel, sizeof(pixel));
	written += sizeof(pixel);
	return 0;
}

/* one bitmap's pixels, read, made the Xbox's and written. largest: the side
past which a level is left out where smaller ones follow */
static int bitmap_convert(uint8_t *data, int order, int largest, char const *name)
{
	static struct pixels_kept *kept;
	static uint32_t kept_count, kept_room;
	struct picture picture;
	uint32_t offset = get32(data + 0x18), size = 0, faces, total = 0, at, index;
	uint32_t starts[32] = { 0 };
	int level, last, skipped = 0, face, moved = 0;
	uint8_t *pixels, *out;

	picture.width = (int)get16(data + 4);
	picture.height = (int)get16(data + 6);
	picture.depth = (int)get16(data + 8);
	picture.type = (int)get16(data + 10);
	picture.format = (int)get16(data + 12);
	picture.flags = (int)get16(data + 14);
	picture.mipmaps = (int)get16(data + 20);
	faces = picture.type == 2 ? 6 : 1;
	if (!picture.width || !picture.height || !picture.depth || picture.width > 4096 || picture.height > 4096 || picture.depth > 512 ||
		!pixel_bits(picture.format) || picture.mipmaps > 12 || (picture.type == 2 && picture.width != picture.height) ||
		((picture.flags & COMPRESSED) != 0) != (picture.format >= DXT1 && picture.format <= DXT5) ||
		(!(picture.flags & LINEAR) && ((picture.width & (picture.width - 1)) || (picture.height & (picture.height - 1)) ||
			(picture.depth & (picture.depth - 1)))) || ((picture.flags & LINEAR) && (picture.type || (picture.flags & COMPRESSED))))
	{
		return bitmap_blank(data, "is of a kind this game does not draw", name);
	}
	/* (levels of sides not powers of two are not drawn: the first alone) */
	last = last_level(&picture);
	for (level = 0; level <= last; level++)
	{
		starts[level] = size;
		size += level_bytes(&picture, level) * faces;
	}
	if (size > get32(data + 0x1c) || size > 0x4000000)
		return bitmap_blank(data, "has fewer pixels than it says", name);
	/* the largest levels, left out: a card of 16 MB has no room for them */
	while (skipped < last && ((picture.width >> skipped) > largest || (picture.height >> skipped) > largest) &&
		!((picture.flags & COMPRESSED) && ((picture.width >> skipped) <= 8 || (picture.height >> skipped) <= 8)))
	{
		skipped++;
	}
	for (index = 0; index < kept_count; index++)
		if (kept[index].source == offset && kept[index].format == ((uint32_t)picture.format << 8 | (uint32_t)order) &&
			kept[index].levels == (uint32_t)((picture.width << 16 | picture.height) ^ last << 28))
		{
			moved = 1;
			break;
		}
	if (!moved)
	{
		int format = picture.format;

		if (kept_count == kept_room)
		{
			struct pixels_kept *more = realloc(kept, (kept_room = kept_room * 2 + 256) * sizeof(*more));

			if (!more)
				return fail("out of memory");
			kept = more;
		}
		pixels = malloc(size - starts[skipped] + 16);
		if (!pixels || !combined_read(offset + starts[skipped], size - starts[skipped], pixels))
			return bitmap_blank(data, "could not be read", name);
		size -= starts[skipped];
		picture.width = LEVEL_SIDE(picture.width, skipped);
		picture.height = LEVEL_SIDE(picture.height, skipped);
		picture.depth = LEVEL_SIDE(picture.depth, skipped);
		picture.mipmaps -= skipped;
		if (order != ORDER_XBOX)
		{
			uint8_t *turned = picture_reorder(&picture, pixels, size, &size, order);

			if (turned)
				pixels = turned;
		}
		last -= skipped;
		{
			uint32_t pitch = (uint32_t)picture.width * pixel_bits(picture.format) / 8, padded = (pitch + 63) & ~63u;
			uint32_t bytes = pixel_bits(picture.format) / 8;
			static const uint8_t face_places[6] = { 0, 2, 1, 3, 4, 5 };

			if (picture.flags & LINEAR)
			{
				total = (padded * picture.height + 127) & ~127u;
				out = calloc(1, total);
				for (index = 0; out && index < (uint32_t)picture.height; index++)
					memcpy(out + index * padded, pixels + index * pitch, pitch);
			}
			else
			{
				for (level = 0, at = 0; level <= last; level++)
				{
					starts[level] = at;
					at += level_bytes(&picture, level) * faces;
				}
				total = ((at / faces + 127) & ~127u) * faces;
				out = calloc(1, total);
				for (face = 0; out && face < (int)faces; face++)
				{
					uint8_t *to = out + total / faces * face;

					for (level = 0; level <= last; level++)
					{
						uint32_t length = level_bytes(&picture, level);
						uint8_t const *from = pixels + starts[level] + face_places[face] * length;

						if (faces == 1)
							from = pixels + starts[level];
						if (picture.flags & COMPRESSED)
							memcpy(to, from, length);
						else
							swizzle(from, to, LEVEL_SIDE(picture.width, level), LEVEL_SIDE(picture.height, level),
								LEVEL_SIDE(picture.depth, level), bytes);
						to += length;
					}
				}
			}
		}
		free(pixels);
		if (!out)
			return fail("out of memory");
		if (written > MAXIMUM_FILE - total - 0x800)
		{
			free(out);
			return fail("the map is too large: with its textures and sounds more than %u MB", (unsigned)(MAXIMUM_FILE >> 20));
		}
		page_write(written, out, total);
		free(out);
		kept[kept_count++] = (struct pixels_kept){ offset, (uint32_t)format << 8 | (uint32_t)order, written, total,
			(uint32_t)(((picture.width << skipped) << 16 | picture.height << skipped) ^ (last + skipped) << 28) };
		written += total;
		index = kept_count - 1;
	}
	else
	{
		picture.width = LEVEL_SIDE(picture.width, skipped);
		picture.height = LEVEL_SIDE(picture.height, skipped);
		picture.depth = LEVEL_SIDE(picture.depth, skipped);
		picture.mipmaps -= skipped;
		if (order != ORDER_XBOX && picture.format != A8R8G8B8 && (picture.format == X8R8G8B8 || picture.format >= DXT1) && picture.format <= DXT5)
			picture.format = picture.format == X8R8G8B8 ? A8R8G8B8 : DXT5;
	}
	put16(data + 4, (uint32_t)picture.width);
	put16(data + 6, (uint32_t)picture.height);
	put16(data + 8, (uint32_t)picture.depth);
	put16(data + 12, (uint32_t)picture.format);
	/* (as Xbox maps have them: the renderer goes by what is swizzled) */
	if (!(picture.flags & (LINEAR | COMPRESSED)))
		picture.flags |= SWIZZLED;
	picture.flags |= CACHED;
	put16(data + 14, (uint32_t)picture.flags);
	put16(data + 16, get16(data + 16) >> skipped);
	put16(data + 18, get16(data + 18) >> skipped);
	put16(data + 20, (uint32_t)picture.mipmaps);
	put32(data + 0x18, kept[index].at);
	put32(data + 0x1c, kept[index].size);
	return 0;
}

static int bitmaps_convert(int largest)
{
	int32_t tag = -1;
	uint8_t *group;
	uint32_t count, index, order;

	reorders_find();
	while ((group = tag_next(0x6269746d, 0x6c, &tag)) != NULL)
	{
		uint8_t *list = block(group + 0x60, 0x30, &count);
		uint32_t handle = tag_handle(tag), total;

		for (index = 0; index < count; index++)
		{
			for (order = 0; order < reorder_count; order++)
				if (reorders[order].handle == handle && reorders[order].bitmap == (int)index && !reorders[order].otherwise)
					break;
			if (bitmap_convert(list + index * 0x30, order < reorder_count ? reorders[order].order : ORDER_XBOX, largest,
				tag_name(tag)))
			{
				return 1;
			}
		}
		tag_table(&total);
		page_progress(200 + (int)(500 * (uint64_t)(tag + 1) / total));
	}
	return 0;
}

/* ---------- sounds */

static int sounds_convert(void)
{
	int32_t tag = -1;
	uint8_t *sound;
	uint32_t total;

	tag_table(&total);
	while ((sound = tag_next(0x736e6421, 0xa4, &tag)) != NULL)
	{
		uint32_t channels = get16(sound + 0x6c) ? 2 : 1, rate = get16(sound + 6) ? 44100 : 22050;
		uint32_t encoded_rate = channels == 1 ? 22050 : rate, ranges, range, permutations, index;
		uint8_t *list = block(sound + 0x98, 0x48, &ranges);
		int failed = 0;

		for (range = 0; range < ranges; range++)
		{
			uint8_t *items = block(list + range * 0x48 + 0x3c, 0x7c, &permutations);

			for (index = 0; index < permutations && !failed; index++)
			{
				uint8_t *item = items + index * 0x7c, *data, *encoded = NULL;
				uint32_t size = get32(item + 0x40), compression = get16(item + 0x28);
				unsigned long made = 0;

				if (!size)
					continue;
				data = size <= 0x4000000 ? malloc(size) : NULL;
				if (!data || !combined_read(get32(item + 0x48), size, data))
				{
					free(data);
					failed = 1;
					break;
				}
				if (compression != 1 || rate != encoded_rate)
				{
					encoded = custom_edition_sounds_encode(data, (long)size, (short)compression, 0, (long)channels, (long)rate,
						(long)encoded_rate, &made);
					free(data);
					data = encoded;
					size = (uint32_t)made;
				}
				if (!data || written > MAXIMUM_FILE - size - 0x800)
				{
					failed = 1;
					free(data);
					break;
				}
				page_write(written, data, size);
				free(data);
				put16(item + 0x28, 1);
				put32(item + 0x38, 0);
				put32(item + 0x40, size);
				put32(item + 0x48, written);
				put32(item + 0x4c, 0);
				written = (written + size + 0x1ff) & ~0x1ffu;
			}
		}
		put16(sound + 0x6e, 1);
		if (channels == 1)
			put16(sound + 6, 0);
		if (failed)
		{
			/* (the game neither plays nor loads a sound of no pitch) */
			put32(sound + 0x98, 0);
			note("The sound \"%s\" could not be read and is silent.", tag_name(tag));
		}
		page_progress(700 + (int)(200 * (uint64_t)(tag + 1) / total));
	}
	return 0;
}

/* ---------- what is left */

/* the map's version in network games: its hash's first long, as
map_share_files.c works it out */
static uint32_t map_version(uint32_t size)
{
	uint32_t count = (size + HASH_PIECE - 1) / HASH_PIECE, index, label = sizeof(HASH_LABEL) - 1, version;
	uint8_t *data = malloc(label + 4 + count * HASH_BYTES), *piece = malloc(HASH_PIECE), hash[HASH_BYTES];

	if (!data || !piece)
		return 1;
	memcpy(data, HASH_LABEL, label);
	put32(data + label, size);
	for (index = 0; index < count; index++)
	{
		uint32_t at = index * HASH_PIECE, bytes = size - at < HASH_PIECE ? size - at : HASH_PIECE;

		if (!source_read(sources[FILE_MAP].context, at, bytes, piece))
			return 1;
		crypto_blake2b(data + label + 4 + index * HASH_BYTES, HASH_BYTES, piece, bytes);
		if (!(index & 63))
			page_progress((int)(150 * (uint64_t)index / count));
	}
	crypto_blake2b(hash, HASH_BYTES, data, label + 4 + count * HASH_BYTES);
	free(data);
	free(piece);
	version = (uint32_t)hash[0] << 24 | (uint32_t)hash[1] << 16 | (uint32_t)hash[2] << 8 | hash[3];
	return version ? version : 1;
}

/* tags of groups the game has not (OpenSauce's) are no tags to it */
static void strangers_empty(void)
{
	uint32_t count, index;
	uint8_t *table = tag_table(&count);

	for (index = 0; index < count; index++)
	{
		uint32_t group = get32(table + index * 32);

		if (group == 0x79656c6f || group == 0x67656c6f || group == 0x67656c63 || group == 0x736e6432)
			put32(table + index * 32 + 0x14, 0);
	}
}

/* ---------- public code */

EXPORT(allocate) void *ce_allocate(uint32_t size) { return malloc(size); }
EXPORT(message) char const *ce_message(void) { return message; }
EXPORT(notes) char const *ce_notes(void) { return notes; }

static void files_set(uint32_t map, uint32_t bitmaps, uint32_t sounds, uint32_t locale)
{
	uint32_t sizes[NUMBER_OF_FILES];
	int index;

	sizes[FILE_MAP] = map;
	sizes[FILE_BITMAPS] = bitmaps;
	sizes[FILE_SOUNDS] = sounds;
	sizes[FILE_LOCALE] = locale;
	for (index = 0; index < NUMBER_OF_FILES; index++)
	{
		sources[index].context = (void *)(intptr_t)index;
		sources[index].read = source_read;
		sources[index].size = sizes[index];
	}
}

/* the resource maps a map needs, a bit each (1 << enum resource_map_type);
-1 for none that can be read */
EXPORT(needs) int ce_needs(uint32_t map)
{
	uint32_t types = 0;
	enum cache_file_status status;

	files_set(map, 0, 0, 0);
	status = cache_file_resource_maps_needed(&sources[FILE_MAP], &types);
	if (status != _cache_file_status_ok)
	{
		fail("%s", cache_file_status_describe(status));
		return -1;
	}
	return (int)types;
}

/* the map converted: 0, or 1 and ce_message's reason. Sizes are 0 for the
resource maps not there */
EXPORT(convert) int ce_convert(uint32_t map, uint32_t bitmaps, uint32_t sounds, uint32_t locale, int largest)
{
	static struct resource_map opened[NUMBER_OF_RESOURCE_MAP_TYPES];
	struct resource_map *resources[NUMBER_OF_RESOURCE_MAP_TYPES] = { NULL };
	struct custom_edition_load_report report;
	struct custom_edition_conversion_report conversion;
	enum cache_file_status status;
	uint8_t header[CACHE_FILE_HEADER_BYTES];
	uint32_t version, count, index;
	uint8_t *scenario, *references, *table;
	int type;

	files_set(map, bitmaps, sounds, locale);
	for (type = _resource_map_bitmaps; type < NUMBER_OF_RESOURCE_MAP_TYPES; type++)
	{
		if (!sources[type].size)
			continue;
		status = resource_map_open(&sources[type], (enum resource_map_type)type, &opened[type]);
		if (status != _cache_file_status_ok)
			return fail("%s.map: %s", resource_map_type_describe((enum resource_map_type)type), cache_file_status_describe(status));
		resources[type] = &opened[type];
	}
	version = map_version(map);
	tags = calloc(1, ROOM);
	if (!tags)
		return fail("out of memory");
	status = custom_edition_cache_load(&sources[FILE_MAP], resources, tags, ROOM, &report);
	if (status != _cache_file_status_ok)
		return fail("%s", cache_file_status_describe(status));
	page_progress(200);
	used = report.tag_data_bytes + report.resource_tag_bytes;
	custom_edition_cache_combine_resource_offsets(tags, used, BITMAPS_AT, SOUNDS_AT);
	written = CACHE_FILE_HEADER_BYTES;
	/* (before the conversion, which silences what is not ADPCM) */
	if (sounds_convert())
		return 1;
	status = custom_edition_cache_convert(tags, used, report.identity.name, &conversion);
	if (status != _cache_file_status_ok)
		return fail("%s", cache_file_status_describe(status));
	strangers_empty();
	if (bitmaps_convert(largest))
		return 1;
	table = tag_table(&count);
	index = get32(tags + 4) & 0xffff;
	if (!table || index >= count || get32(table + index * 32 + 0x14) - BASE > used - 0x5b0)
		return fail("the map has no scenario");
	/* (the levels are moved to where they leave the most room) */
	if (models_convert(&report, ROOM))
		return 1;
	table = tag_table(&count);
	scenario = tags + (get32(table + index * 32 + 0x14) - BASE);
	references = block(scenario + 0x5a4, 0x20, &count);
	written = (written + 0x7ff) & ~0x7ffu;
	for (index = 0; index < count; index++)
		if (level_convert(references + index * 0x20))
			return 1;
	used = (used + 0x1ff) & ~0x1ffu;
	if (written > MAXIMUM_FILE - used)
		return fail("the map is too large: with its textures and sounds more than %u MB", (unsigned)(MAXIMUM_FILE >> 20));
	page_write(written, tags, used);
	if (!source_read(sources[FILE_MAP].context, 0, sizeof(header), header))
		return fail("the map could not be read");
	put32(header + 4, CACHE_FILE_VERSION_XBOX);
	put32(header + 8, written + used);
	put32(header + 12, 0);
	put32(header + 0x10, written);
	put32(header + 0x14, used);
	/* (what a map's build is asked for: it plays with the desktop's) */
	memset(header + CONVERTED_AT, 0, 0x7fc - CONVERTED_AT);
	put32(header + CONVERTED_AT, CONVERTED_SIGNATURE);
	put32(header + CONVERTED_AT + 4, CONVERTED_VERSION);
	put32(header + CONVERTED_AT + 8, version);
	put32(header + CONVERTED_AT + 12, conversion.behaviours);
	put32(header + CONVERTED_AT + 16, get32(references + 8));
	page_write(0, header, sizeof(header));
	page_progress(900);
	return 0;
}
