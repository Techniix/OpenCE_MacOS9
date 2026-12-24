/* what custom_edition_sounds.c wants of the game's headers, for the converter
alone (convert_ce.c); every other header here is this one */
#ifndef __CONVERTER_CSERIES_H
#define __CONVERTER_CSERIES_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char byte;
typedef unsigned char boolean;
typedef unsigned short word;
typedef float real;

#define TRUE 1
#define FALSE 0
#undef NONE
#define NONE (-1)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define PIN(value, low, high) ((value) < (low) ? (low) : (value) > (high) ? (high) : (value))

enum { _error_silent };
void error(int priority, char const *format, ...);

struct tag_reference { uint32_t group; uint32_t name; int32_t length; int32_t index; };
struct tag_block { int32_t count; uint32_t address; uint32_t definition; };
struct tag_data { int32_t size; uint32_t flags; int32_t file_offset; uint32_t address; uint32_t definition; };

enum { SOUND_DEFINITION_TAG = 'snd!' };

/* (source/sound/sound_definitions.h: the parts that are used) */
struct sound_permutation
{
	byte reserved[0x28];
	short compression;
	short next;
	byte cache[0x0c];
	int32_t sample_buffer_size;
	int32_t runtime_tag_index;
	struct tag_data samples;
};
struct sound_pitch_range { byte reserved[0x3c]; struct tag_block permutations; };
struct sound_definition
{
	byte reserved[6];
	short sample_rate;
	byte reserved2[0x64];
	short encoding;
	short compression;
	byte reserved3[0x28];
	struct tag_block pitch_ranges;
};

#endif
