/*
CUSTOM_EDITION_CONVERTED.H

Halo Custom Edition maps on the PowerPC builds (custom_edition_converted.c).

These builds cannot read a Custom Edition map as it is: its numbers are the
other way round, and there is no memory for the 23 MB tag cache of its own
and the geometry made beside it. The converter on the player's PC
(port/macos9/converter) makes it a map of the Xbox's kind instead, linked to
Custom Edition's address, with a few longs of its own in the header. It loads
into the game's own tag cache, which these builds have 23 MB for.

CUSTOM_EDITION_CONVERTED is defined where only such maps load.
*/

#ifndef __CUSTOM_EDITION_CONVERTED_H
#define __CUSTOM_EDITION_CONVERTED_H

#include "halo_port_capacity.h"
#include "cache_file_formats.h"

#ifdef CUSTOM_EDITION_CONVERTED

/* the header's longs that are the converter's (convert_ce.c) */
struct converted_map_mark
{
	unsigned long signature;
	unsigned long converter_version;
	/* the map's version in network games (map_share_hash_version): the
	Custom Edition file's, which this file's hash is not */
	unsigned long map_version;
	unsigned long behaviours;
	unsigned long structure_bsp_address;
};

/* What the file is, from its first CACHE_FILE_HEADER_BYTES bytes: whether it
is a converted map this build can load; else *problem says why not */
boolean custom_edition_converted_identify(
	struct cache_file_source *source,
	struct cache_file_identity *identity,
	struct converted_map_mark *mark,
	char const **problem);

/* the map's tags (its file open in source) read into the tag cache, moved to
where that is, checked, and its scripts given this build's functions */
boolean custom_edition_converted_load(
	struct cache_file_source *source,
	struct cache_file_identity const *identity,
	unsigned char *tag_cache,
	char const *map_name);

#endif

#endif
