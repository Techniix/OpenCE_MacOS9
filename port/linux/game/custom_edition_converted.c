/*
CUSTOM_EDITION_CONVERTED.C

(custom_edition_converted.h)

The file is as untrusted as any map: the header is checked here, the tags by
the validator, as an Xbox map's are, before anything reads them.
*/

/* ---------- headers */

#include "cseries.h"
#include "errors.h"
#include "tag_files/files.h"
#include "tag_files/tag_files.h"
#include "cache/cache_files.h"
#include "cache/physical_memory_map.h"
#include "custom_edition_cache.h"
#include "custom_edition_converted.h"
#include "tag_schema.h"

#include <string.h>

#ifdef CUSTOM_EDITION_CONVERTED

/* ---------- constants */

enum
{
	HEADER_SIGNATURE = 'head',
	FOOTER_SIGNATURE = 'foot',
	MARK_SIGNATURE = 'ceMc',
	MARK_OFFSET = 0x70,
	CONVERTER_VERSION = 1,
	/* a file is read so much at a time (the platform's window is watched for
	writes in pages) */
	READ_BYTES = 0x40000,
};

/* ---------- public code */

/* (cache_files.c) */
boolean cache_file_relocate_linked_tags(unsigned long link_address, long tag_data_size);
struct cache_file_tag_header;
void tags_header_register_vertex_and_index_buffers(struct cache_file_tag_header *header);

boolean custom_edition_converted_identify(
	struct cache_file_source *source,
	struct cache_file_identity *identity,
	struct converted_map_mark *mark,
	char const **problem)
{
	static byte header[CACHE_FILE_HEADER_BYTES];
	long const *longs = (long const *)header;

	csmemset(identity, 0, sizeof(*identity));
	csmemset(mark, 0, sizeof(*mark));
	*problem = "it could not be read";
	if (source->size < CACHE_FILE_HEADER_BYTES || !source->read(source->context, 0, CACHE_FILE_HEADER_BYTES, header))
		return FALSE;
	csmemcpy(mark, header + MARK_OFFSET, sizeof(*mark));
	if (longs[0] != HEADER_SIGNATURE || longs[(CACHE_FILE_HEADER_BYTES / 4) - 1] != FOOTER_SIGNATURE ||
		mark->signature != MARK_SIGNATURE)
	{
		*problem = "it is not a map converted for this computer. Convert the Custom Edition map with \"Halo Disc to Mac\" first";
		return FALSE;
	}
	if (mark->converter_version != CONVERTER_VERSION)
	{
		*problem = "it was converted by another version of the converter. Convert it again";
		return FALSE;
	}
	identity->format = _cache_file_format_custom_edition_cache;
	identity->file_size = source->size;
	identity->version = longs[1];
	identity->file_length = (uint32_t)longs[2];
	identity->tag_data_offset = (uint32_t)longs[4];
	identity->tag_data_size = (uint32_t)longs[5];
	identity->scenario_type = *(short const *)(header + 0x60);
	identity->checksum = *(uint32_t const *)(header + 0x64);
	csmemcpy(identity->name, header + 0x20, sizeof(identity->name) - 1);
	csmemcpy(identity->build, header + 0x40, sizeof(identity->build) - 1);
	if (identity->file_length > source->size)
	{
		*problem = "the file is cut short: copy it again";
		return FALSE;
	}
	if (identity->version != 5 || identity->tag_data_offset < CACHE_FILE_HEADER_BYTES ||
		identity->tag_data_size > TAG_CACHE_SIZE || identity->tag_data_offset > identity->file_length ||
		identity->tag_data_size > identity->file_length - identity->tag_data_offset)
	{
		*problem = "its header is damaged";
		return FALSE;
	}

	return TRUE;
}

boolean custom_edition_converted_load(
	struct cache_file_source *source,
	struct cache_file_identity const *identity,
	unsigned char *tag_cache,
	char const *map_name)
{
	struct tag_validate_file_range range;
	unsigned long at;

	for (at = 0; at < identity->tag_data_size; at += READ_BYTES)
	{
		if (!source->read(source->context, identity->tag_data_offset + at, MIN(READ_BYTES, identity->tag_data_size - at),
			tag_cache + at))
		{
			error(_error_silent, "custom edition: the tags of '%s' could not be read", map_name);
			return FALSE;
		}
	}
	/* (tags that did not all move are refused by the validator, which finds
	their pointers outside the tag cache) */
	if (!cache_file_relocate_linked_tags(CUSTOM_EDITION_TAG_CACHE_ADDRESS, (long)identity->tag_data_size))
		error(_error_silent, "custom edition: the tags of '%s' could not all be relocated", map_name);
	range.offset = 0;
	range.size = identity->file_length;
	if (!tag_validate_converted_tags(tag_cache, (long)identity->tag_data_size, TAG_CACHE_SIZE, &range, 1, map_name))
		return FALSE;
	if (tag_validate_corrections())
		error(_error_silent, "custom edition: the map's tags needed %ld corrections (above)", tag_validate_corrections());
	tags_header_register_vertex_and_index_buffers((struct cache_file_tag_header *)tag_cache);

	return TRUE;
}

#endif
