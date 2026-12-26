/*
RETRO_INTERNAL.H

What the parts of port/retro_gl share: the Xbox Direct3D 8 device on
OpenGL 1.1 (retro_device.c), its vertex programs run on the processor
(retro_vertex.c), its pixel shaders mapped onto the texture units
(retro_pixel.c) and its textures (retro_textures.c).

The game draws through the Xbox's Direct3D 8 (the XDK's inline functions,
which keep simple state in D3D__RenderState and call the device for the
rest), as on every other build; port/linux/src/d3d8_gl.c is that device on
OpenGL 4.5, and its comments explain the Xbox's conventions this keeps.
*/

#ifndef __RETRO_INTERNAL_H
#define __RETRO_INTERNAL_H

#include "platform.h"
#include "retro_gl.h"

/* ---------- vertex programs (retro_vertex.c) */

#define RETRO_ATTRIBUTE_COUNT 16
#define RETRO_CONSTANT_COUNT 192
/* Direct3D's constant register -96 is the hardware's 0 */
#define RETRO_CONSTANT_BIAS 96

struct retro_vertex_element
{
	unsigned char reg;
	unsigned char stream;
	unsigned char type;
	unsigned char bytes;
	unsigned short offset;
};

/* an instruction decoded once (retro_vertex_program_decode) */
struct retro_vertex_operand
{
	unsigned char mux;
	unsigned char index;
	unsigned char negate;
	unsigned char swizzle[4];
};

struct retro_vertex_instruction
{
	unsigned char mac, ilu;
	unsigned char mac_mask, ilu_mask, output_mask;
	unsigned char temporary, ilu_temporary;
	unsigned char output_register, output_address, output_from_ilu;
	unsigned char relative;
	/* the screen-space conversion's reciprocal of the clip-space w: the
	position before it is kept (retro_vertex_run) */
	unsigned char captures_clip;
	/* the operands the units read (1 A, 2 B, 4 C): the others are not fetched */
	unsigned char reads;
	unsigned short constant;
	unsigned short input;
	struct retro_vertex_operand a, b, c;
};

struct retro_vertex_program
{
	unsigned long signature;
	unsigned long id;
	struct retro_vertex_instruction *instructions;
	unsigned long instruction_count;
	struct retro_vertex_element elements[RETRO_ATTRIBUTE_COUNT];
	unsigned long element_count;
	/* it reads c[a0 + n]: a model's nodes */
	BOOL relative;
};

/* a vertex as the program leaves it, ready for OpenGL 1.1: the position
in OpenGL's clip space, the colors clamped and as bytes (RGBA), four
texture coordinates (s, t, r, q) and the fog factor */
struct retro_vertex
{
	float position[4];
	unsigned char diffuse[4];
	unsigned char specular[4];
	float texture[4][4];
	float fog;
};

/* the state a vertex program reads besides its inputs */
struct retro_vertex_state
{
	const float (*constants)[4];
	float viewport_scale[4];
	float viewport_offset[4];
	/* the columns the menus shift by to center on a wide screen */
	float screen_offset;
};

void retro_vertex_program_decode(struct retro_vertex_program *program, const DWORD *instructions,
	unsigned long instruction_count);
/* runs the program on inputs (16 registers of 4 floats), writing out */
void retro_vertex_run(const struct retro_vertex_program *program, const struct retro_vertex_state *state,
	const float (*inputs)[4], struct retro_vertex *out);
/* one attribute of the stream's format as 4 floats */
void retro_vertex_fetch(const struct retro_vertex_element *element, const unsigned char *source, float *value);
unsigned long retro_vertex_type_bytes(unsigned long type);
void retro_vertex_declaration_parse(struct retro_vertex_program *program, const DWORD *declaration);

/* a glow's combiners: its color by the texture, and by the texture's sixth power
white. A unit multiplies by the texture alone, and the white would be all over
it: so it is left out (v1's alpha says how much of it there is) */
#define RETRO_HOT_CORE(abcd, efg) ((abcd) == 0x050f0004 && ((efg) & 0xffffff00) == 0x0c0d1400)

/* ---------- trees far off (retro_crowns.c) */

struct retro_crown
{
	/* in the source's format, and a list of triangles of them */
	const unsigned char *vertices;
	const WORD *indices;
	unsigned long vertex_count, index_count;
};

/* what to draw for triangles that are a tree's crown of so many pixels; NULL
for them as they are. The position is three floats at an offset of each vertex */
const struct retro_crown *retro_crown_find(const unsigned char *source, unsigned long stride,
	unsigned long position_offset, const WORD *indices, unsigned long index_count, BOOL strip, float pixels);

/* ---------- vertex programs and combiners compiled together (retro_pipeline.c) */

struct retro_pipeline_draw
{
	/* where each of the program's elements starts at the first vertex (NULL
	for one no stream gives), and how far on the next vertex's is */
	const unsigned char *bases[RETRO_ATTRIBUTE_COUNT];
	unsigned long strides[RETRO_ATTRIBUTE_COUNT];
	/* what no stream gives: 16 registers of 4 */
	const float *attributes;
	/* which vertices, from the bases on; NULL for all in order */
	const unsigned short *list;
	/* the numbers of attributes that are nothing and one (a bit each, of 16
	by 4), for this draw's pipeline to be made without them */
	unsigned long zeros[2], ones[2];
};

struct retro_pipeline_result
{
	/* the coordinates written of each stage's texture: 2, or 4 */
	int texture_size[4];
	/* one color for the draw (not written in the vertices) */
	int color_uniform;
	unsigned char color[4];
};

/* runs count vertices into out: the position, the coordinates of the stages
asked for (a bit each), and the color the combiners make with the textures
given (retro_pixel_textures). NULL if it cannot: the plain forms can */
const struct retro_pipeline_result *retro_pipeline_run(const struct retro_vertex_program *program,
	const struct retro_vertex_state *state, const struct retro_pipeline_draw *draw, unsigned long textures,
	unsigned long stages, unsigned long count, struct retro_vertex *out);
/* the first vertex's colors and fog, which judge what the units do; FALSE if
it cannot */
BOOL retro_pipeline_judge(const struct retro_vertex_program *program, const struct retro_vertex_state *state,
	const struct retro_pipeline_draw *draw, struct retro_vertex *out);

/* ---------- textures (retro_textures.c) */

struct retro_texture
{
	RGLuint name;
	/* texture coordinates times these reach the uploaded texture's: an
	Xbox linear texture is addressed in texels, a swizzled one from 0 to 1 */
	float coordinate_scale[2];
	/* it has transparent or partly transparent texels */
	int has_alpha;
	/* it has all its levels: OpenGL takes a mipmap filter on a texture
	without them for no texture at all, and draws white */
	int has_mipmaps;
};

/* the OpenGL texture for a Direct3D texture header (and the palette of a
P8 one); FALSE where there is none to be had (a cube or volume texture,
a render target, out of memory): the stage is then left out */
int retro_texture_get(const D3DBaseTexture *texture, const D3DPalette *palette, struct retro_texture *result);
void retro_textures_begin_frame(unsigned long frame);
/* its color on the whole; TRUE where all of it is that one color */
BOOL retro_texture_average(const D3DBaseTexture *texture, const D3DPalette *palette, float *result);
/* its largest level's texels, for free() (NULL: a kind these have not), and a
number that changes when they are written */
unsigned long *retro_texture_texels(const D3DBaseTexture *texture, unsigned long *width, unsigned long *height);
unsigned long retro_texture_generation(const D3DBaseTexture *texture);
/* a texture of the caller's own, made (0) or made again; smooth: in 8 bits a
color where the card has them */
void retro_texture_make(RGLuint *name, const unsigned char *rgba, unsigned long width, unsigned long height, BOOL smooth);
/* the HUD's meters (retro_meter.c) */
int retro_meter_shader(void);
int retro_meter_prepare(struct retro_vertex *vertices, unsigned long count);
/* the fog, and the objects' shadows (retro_effects.c) */
int retro_fog_shader(void);
struct retro_fog_pass
{
	RGLuint name;
	int stage;
	unsigned char color[4];
};
int retro_fog_passes(struct retro_fog_pass *passes);
/* whether any of these is thick enough in it to be seen */
int retro_fog_reaches(const struct retro_fog_pass *pass, const struct retro_vertex *vertices, unsigned long count);
int retro_mirror_mask_shader(void);
int retro_mirror_mask_prepare(void);
int retro_shadow_model_shader(void);
void retro_shadow_clear(void);
void retro_shadow_model(const struct retro_vertex *vertices, unsigned long count, const unsigned short *indices,
	unsigned long index_count, BOOL strip);
int retro_shadow_shader(void);
int retro_shadow_prepare(struct retro_vertex *vertices, unsigned long count);
/* a texture was deleted: its name may be given again (retro_pixel.c) */
void retro_pixel_texture_gone(RGLuint name);
/* another texture was bound to the unit in use; and a context that knows
nothing yet */
void retro_pixel_bound(RGLuint name);
void retro_pixel_units_forget(void);
/* display.old_card_detail, and what "auto" is on this machine (the system's
part of the port says; 2 all, 1 reduced, 0 low) */
int retro_detail(void);
int retro_machine_detail(void);
/* port/linux/game/old_card_detail.c */
void old_card_detail_apply(int detail);
void old_card_detail_frame(void);
/* whether a texture's texels are a render target's (the device knows) */
int retro_device_is_render_target(DWORD data);

/* ---------- the device (retro_device.c) */

extern DWORD D3D__RenderState[D3DRS_MAX];
extern DWORD D3D__TextureState[D3DTSS_MAXSTAGES][D3DTSS_MAX];

/* the device's textures and their palettes, as SetTexture left them */
const D3DBaseTexture *retro_device_texture(int stage);
const D3DPalette *retro_device_palette(int stage);

/* ---------- pixel shaders (retro_pixel.c) */

/* the texture units' setup for the draw about to be made: which stage's
texture and coordinates each unit takes (-1 for none), and whether the
vertices' diffuse color is used at all; the units' state is set here */
struct retro_pixel_setup
{
	int unit_stage[4];
	int units;
	/* each unit's texture coordinates times these (retro_texture's) */
	float texture_scale[4][2];
	/* the vertices' diffuse color is drawn with (else white) */
	int diffuse;
	/* passes the draw needs (1 for now) */
	int passes;
};

extern struct retro_pixel_statistics
{
	unsigned long judged, combiner_runs;
} retro_pixel_statistics;
/* the shader's combiners, as a number (each logged once by it) */
unsigned long retro_pixel_hash(void);
void retro_pixel_hash_update(void);
int retro_pixel_prepare(struct retro_pixel_setup *setup, const struct retro_vertex *first_vertex);
/* each vertex's color as the pixel shader makes it with its textures white
(retro_pixel.c): what the texture units then multiply the textures into */
/* the textures' values in that, after retro_pixel_prepare: a bit for each
stage's each component, 1 or 0 */
unsigned long retro_pixel_textures(void);
/* their values, 4 to a stage */
const float *retro_pixel_texture_values(void);
/* what the combiners make of a meter's texel, whole, of that luminance; and a
texture alone on the first unit, times the vertices' color */
void retro_pixel_meter(const struct retro_vertex *vertex, float order, float *result);
void retro_pixel_bind_plain(RGLuint name);
void retro_pixel_vertex_colors(struct retro_vertex *vertices, unsigned long count);

float retro_dword_to_float(DWORD value);
void retro_color_to_floats(D3DCOLOR color, float *rgba);

/* another detail while the game runs, and what was made for the last gone */
void retro_detail_change(int level);
void retro_textures_forget(void);
void retro_pixel_forget(void);

/* ---------- the benchmark (retro_benchmark.c) */

/* since the last time it was asked; times in nanoseconds */
struct retro_device_statistics
{
	unsigned long draws, skipped, vertices, judged, combiner_runs;
	unsigned long long vertex_time, pixel_time, submit_time, swap_time;
};
void retro_device_statistics(struct retro_device_statistics *result);

/* since the start, and as it is now */
struct retro_texture_statistics
{
	unsigned long uploads, upload_bytes, kept, frame_bytes, all_bytes, budget;
};
void retro_textures_statistics(struct retro_texture_statistics *result);

void retro_device_state_forget(void);
/* the screen in the window: left, bottom, width, height */
const int *retro_device_area(void);

extern BOOL benchmark_running;
void retro_benchmark_start(void);
int retro_device_gl_ready(void);
/* the picture just drawn, before it is shown */
void retro_benchmark_picture(const int *area);

#endif
