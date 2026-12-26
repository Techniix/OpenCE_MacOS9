/*
RETRO_PIXEL.C

The Xbox pixel shaders (the NV2A's texture stages and register combiners,
held in the pixel shader render states: port/linux/src/nv2a_psh.c reads
them in full, and this follows it) on the texture units of a card of the
time.

The register combiners compute far more than OpenGL 1.1's texture
environment can: up to eight stages of products, sums, dot products and
multiplexes of four textures, two colors, the fog and constants. Here the
combiners themselves run on the processor, once for each vertex
(retro_pixel_vertex_color), with each texture the draw samples standing in
as white: what comes out is everything the shader does with the vertex
colors, the constants and the fog, and becomes the vertex's color, which
the texture units then multiply by the textures (in stage order, up to the
card's units). A texture the result does not change with (its stage white
or black gives the same color) is left off. Where the card has the combine
environment, a texture multiplies the color, the alpha or both, as the
shader does, its alpha the right way round or the other, and what a shader
doubles (a detail map's usual blend) is doubled. That is exact for the many
shaders that are a texture times a color, a tint or a fade (the menus, the
HUD, the text), and close for the others, which mix their textures in ways
the units cannot; each new shader is logged once with what it reads.
*/

#include "retro_internal.h"

#include <stddef.h>
#include <string.h>

enum
{
	_register_zero = 0,
	_register_c0 = 1,
	_register_c1 = 2,
	_register_fog = 3,
	_register_v0 = 4,
	_register_v1 = 5,
	_register_t0 = 8,
	_register_t1 = 9,
	_register_t2 = 10,
	_register_t3 = 11,
	_register_r0 = 12,
	_register_r1 = 13,
	_register_v1r0_sum = 14,
	_register_ef_product = 15,
};

enum
{
	_mode_none = 0x00,
	_mode_project2d = 0x01,
	_mode_cube_map = 0x03,
	_mode_passthru = 0x04,
	_mode_clip_plane = 0x05,
	_mode_dot_st = 0x09,
	_mode_dot_product = 0x11,
};

/* the registers a combiner input word's four bytes read, a bit each */
static unsigned long input_registers(DWORD inputs)
{
	unsigned long registers = 0;
	int byte;

	for (byte = 0; byte < 4; byte++)
		registers |= 1UL << ((inputs >> (byte * 8)) & 0x0f);
	return registers;
}

/* every register the shader reads in its stages and final combiner */
static unsigned long shader_registers(void)
{
	unsigned long count = D3D__RenderState[D3DRS_PSCOMBINERCOUNT] & 0xff;
	unsigned long registers = 0, stage;
	DWORD final_efg = D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSEFG];

	if (count > 8)
		count = 8;
	for (stage = 0; stage < count; stage++)
	{
		registers |= input_registers(D3D__RenderState[D3DRS_PSRGBINPUTS0 + stage]);
		registers |= input_registers(D3D__RenderState[D3DRS_PSALPHAINPUTS0 + stage]);
	}
	registers |= input_registers(D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSABCD]);
	/* G, the alpha (EFG's second byte; the first holds flags); E and F only
	where A to D read their product */
	registers |= 1UL << ((final_efg >> 8) & 0x0f);
	if (registers & (1UL << _register_ef_product))
		registers |= (1UL << ((final_efg >> 24) & 0x0f)) | (1UL << ((final_efg >> 16) & 0x0f));
	return registers & ~1UL;
}

/* ---------- the shaders seen, logged once each */

#define LOGGED_SHADER_COUNT 512

static unsigned long logged_hashes[LOGGED_SHADER_COUNT];
static unsigned long logged_count;

static unsigned long hash_now;

unsigned long retro_pixel_hash(void)
{
	return hash_now;
}

/* the shader the state has now: once for a draw, which asks for it several
times */
void retro_pixel_hash_update(void)
{
	unsigned long hash = 2166136261UL, index;

	for (index = 0; index < 8; index++)
	{
		hash = (hash ^ D3D__RenderState[D3DRS_PSRGBINPUTS0 + index]) * 16777619UL;
		hash = (hash ^ D3D__RenderState[D3DRS_PSALPHAINPUTS0 + index]) * 16777619UL;
		hash = (hash ^ D3D__RenderState[D3DRS_PSRGBOUTPUTS0 + index]) * 16777619UL;
		hash = (hash ^ D3D__RenderState[D3DRS_PSALPHAOUTPUTS0 + index]) * 16777619UL;
	}
	hash = (hash ^ D3D__RenderState[D3DRS_PSCOMBINERCOUNT]) * 16777619UL;
	hash = (hash ^ D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSABCD]) * 16777619UL;
	hash = (hash ^ D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSEFG]) * 16777619UL;
	hash = (hash ^ D3D__RenderState[D3DRS_PSTEXTUREMODES]) * 16777619UL;
	hash_now = hash;
}

static void shader_log(unsigned long registers)
{
	unsigned long hash = retro_pixel_hash(), index, count;
	char reads[64];
	static const char *names[16] =
	{
		"", "c0", "c1", "fog", "v0", "v1", "?6", "?7", "t0", "t1", "t2", "t3", "r0", "r1", "v1r0", "ef",
	};

	for (index = 0; index < logged_count; index++)
	{
		if (logged_hashes[index] == hash)
			return;
	}
	if (logged_count == LOGGED_SHADER_COUNT)
		return;
	logged_hashes[logged_count++] = hash;
	reads[0] = '\0';
	for (index = 1; index < 16; index++)
	{
		if (registers & (1UL << index))
		{
			strcat(reads, " ");
			strcat(reads, names[index]);
		}
	}
	count = D3D__RenderState[D3DRS_PSCOMBINERCOUNT] & 0xff;
	platform_log("pixel shader %08lx: %lu stages, modes %05lx, reads%s; final %08lx %08lx; stage 0 %08lx %08lx",
		hash, count, (unsigned long)D3D__RenderState[D3DRS_PSTEXTUREMODES] & 0xfffff, reads,
		(unsigned long)D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSABCD],
		(unsigned long)D3D__RenderState[D3DRS_PSFINALCOMBINERINPUTSEFG],
		(unsigned long)D3D__RenderState[D3DRS_PSRGBINPUTS0], (unsigned long)D3D__RenderState[D3DRS_PSRGBOUTPUTS0]);
	/* (each stage: color inputs and outputs, alpha inputs and outputs) */
	for (index = 0; index < count && index < 8; index++)
		platform_log("pixel shader %08lx stage %lu: %08lx %08lx, alpha %08lx %08lx", hash, index,
			(unsigned long)D3D__RenderState[D3DRS_PSRGBINPUTS0 + index],
			(unsigned long)D3D__RenderState[D3DRS_PSRGBOUTPUTS0 + index],
			(unsigned long)D3D__RenderState[D3DRS_PSALPHAINPUTS0 + index],
			(unsigned long)D3D__RenderState[D3DRS_PSALPHAOUTPUTS0 + index]);
}

/* ---------- the combiners on the processor (as nv2a_psh.c) */

/* an input register's value as a combiner reads it: a byte of the input
word (register, alpha bit, mapping) */
static void combiner_input(const float (*registers)[4], unsigned long input, int alpha_portion, float *out)
{
	const float *source = registers[input & 0x0f];
	int alpha_channel = (input & 0x10) != 0;
	int component;

	for (component = 0; component < 3; component++)
	{
		float value = alpha_portion ? source[alpha_channel ? 3 : 2] : alpha_channel ? source[3] : source[component];
		float positive = value > 0.0f ? value : 0.0f;

		switch (input & 0xe0)
		{
		case 0x00: value = positive; break;
		case 0x20: value = 1.0f - (value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value); break;
		case 0x40: value = 2.0f * positive - 1.0f; break;
		case 0x60: value = 1.0f - 2.0f * positive; break;
		case 0x80: value = positive - 0.5f; break;
		case 0xa0: value = 0.5f - positive; break;
		case 0xc0: break;
		default: value = -value; break;
		}
		out[component] = value;
	}
}

static float output_mapped(float value, unsigned long flags)
{
	switch (flags & 0x38)
	{
	case 0x08: value = value - 0.5f; break;
	case 0x10: value = value * 2.0f; break;
	case 0x18: value = (value - 0.5f) * 2.0f; break;
	case 0x20: value = value * 4.0f; break;
	case 0x30: value = value * 0.5f; break;
	default: break;
	}
	return value < -1.0f ? -1.0f : value > 1.0f ? 1.0f : value;
}

static float unit_clamp(float value)
{
	return value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;
}

/* the final combiner's inputs: the unsigned identity and invert only */
static void final_input(const float (*registers)[4], unsigned long input, int alpha_portion, float *out)
{
	const float *source = registers[input & 0x0f];
	int alpha_channel = (input & 0x10) != 0;
	int component;

	for (component = 0; component < 3; component++)
	{
		float value = alpha_portion ? source[alpha_channel ? 3 : 2] : alpha_channel ? source[3] : source[component];

		value = unit_clamp(value);
		out[component] = (input & 0x20) ? 1.0f - value : value;
	}
}

/* what the pixel shader makes of these inputs (each RGBA, 0 to 1): the
diffuse and specular colors, the fog factor and the four textures */
/* for the log: what was judged and how often the combiners ran on the
processor since it was last asked */
struct retro_pixel_statistics retro_pixel_statistics;

static void combiners_run(const float *diffuse, const float *specular, float fog_factor, const float (*textures)[4],
	float *result)
{
	/* (indexed as the registers are: zero, c0, c1, fog, v0, v1, -, -, t0 to
	t3, r0, r1, v1r0 sum, ef product) */
	float registers[16][4];
	DWORD *state = D3D__RenderState;
	unsigned long count = state[D3DRS_PSCOMBINERCOUNT] & 0xff;
	BOOL unique_c0 = (state[D3DRS_PSCOMBINERCOUNT] & 0x1000) != 0;
	BOOL unique_c1 = (state[D3DRS_PSCOMBINERCOUNT] & 0x10000) != 0;
	BOOL mux_msb = (state[D3DRS_PSCOMBINERCOUNT] & 0x100) != 0;
	DWORD final_abcd = state[D3DRS_PSFINALCOMBINERINPUTSABCD];
	DWORD final_efg = state[D3DRS_PSFINALCOMBINERINPUTSEFG];
	unsigned long stage;
	int component;

	retro_pixel_statistics.combiner_runs++;
	memset(registers, 0, sizeof(registers));
	retro_color_to_floats(state[D3DRS_FOGCOLOR], registers[_register_fog]);
	registers[_register_fog][3] = unit_clamp(fog_factor);
	memcpy(registers[_register_v0], diffuse, sizeof(registers[0]));
	memcpy(registers[_register_v1], specular, sizeof(registers[0]));
	if (RETRO_HOT_CORE(final_abcd, final_efg))
		registers[_register_v1][3] = 0.0f;
	for (stage = 0; stage < 4; stage++)
		memcpy(registers[_register_t0 + stage], textures[stage], sizeof(registers[0]));
	registers[_register_r0][3] = textures[0][3];
	if (count > 8)
		count = 8;
	for (stage = 0; stage < count; stage++)
	{
		float products[2][3][3]; /* [portion][ab, cd, sum][component] */
		int portion;

		retro_color_to_floats(state[D3DRS_PSCONSTANT0_0 + (unique_c0 ? stage : 0)], registers[_register_c0]);
		retro_color_to_floats(state[D3DRS_PSCONSTANT1_0 + (unique_c1 ? stage : 0)], registers[_register_c1]);
		for (portion = 0; portion < 2; portion++)
		{
			DWORD inputs = portion ? state[D3DRS_PSALPHAINPUTS0 + stage] : state[D3DRS_PSRGBINPUTS0 + stage];
			DWORD outputs = portion ? state[D3DRS_PSALPHAOUTPUTS0 + stage] : state[D3DRS_PSRGBOUTPUTS0 + stage];
			unsigned long flags = outputs >> 12;
			float a[3], b[3], c[3], d[3];

			combiner_input((const float (*)[4])registers, (inputs >> 24) & 0xff, portion, a);
			combiner_input((const float (*)[4])registers, (inputs >> 16) & 0xff, portion, b);
			combiner_input((const float (*)[4])registers, (inputs >> 8) & 0xff, portion, c);
			combiner_input((const float (*)[4])registers, inputs & 0xff, portion, d);
			for (component = 0; component < 3; component++)
			{
				float ab = !portion && (flags & 0x02) ? a[0] * b[0] + a[1] * b[1] + a[2] * b[2] : a[component] * b[component];
				float cd = !portion && (flags & 0x01) ? c[0] * d[0] + c[1] * d[1] + c[2] * d[2] : c[component] * d[component];
				float sum;

				if (flags & 0x04)
					sum = (mux_msb ? registers[_register_r0][3] >= 0.5f :
						((int)(registers[_register_r0][3] * 255.0f + 0.5f) & 1) != 0) ? cd : ab;
				else
					sum = ab + cd;
				products[portion][0][component] = output_mapped(ab, flags);
				products[portion][1][component] = output_mapped(cd, flags);
				products[portion][2][component] = output_mapped(sum, flags);
			}
		}
		/* written back only after both portions have read */
		for (portion = 0; portion < 2; portion++)
		{
			DWORD outputs = portion ? state[D3DRS_PSALPHAOUTPUTS0 + stage] : state[D3DRS_PSRGBOUTPUTS0 + stage];
			unsigned long flags = outputs >> 12;
			unsigned long destinations[3];
			int which;

			destinations[0] = (outputs >> 4) & 0x0f;
			destinations[1] = outputs & 0x0f;
			destinations[2] = (outputs >> 8) & 0x0f;
			for (which = 0; which < 3; which++)
			{
				unsigned long reg = destinations[which];

				/* (only v0, v1, t0 to t3, r0 and r1 take results) */
				if (reg != _register_v0 && reg != _register_v1 && (reg < _register_t0 || reg > _register_r1))
					continue;
				if (portion)
				{
					registers[reg][3] = products[1][which][0];
				}
				else
				{
					for (component = 0; component < 3; component++)
						registers[reg][component] = products[0][which][component];
					if ((which == 0 && (flags & 0x80)) || (which == 1 && (flags & 0x40)))
						registers[reg][3] = products[0][which][2];
				}
			}
		}
	}
	if (final_abcd == 0 && final_efg == 0)
	{
		for (component = 0; component < 4; component++)
			result[component] = unit_clamp(registers[_register_r0][component]);
		return;
	}
	retro_color_to_floats(state[D3DRS_PSFINALCOMBINERCONSTANT0], registers[_register_c0]);
	retro_color_to_floats(state[D3DRS_PSFINALCOMBINERCONSTANT1], registers[_register_c1]);
	{
		unsigned long settings = final_efg & 0xff;
		float e[3], f[3], fa[3], fb[3], fc[3], fd[3], fg[3];

		final_input((const float (*)[4])registers, (final_efg >> 24) & 0xff, FALSE, e);
		final_input((const float (*)[4])registers, (final_efg >> 16) & 0xff, FALSE, f);
		for (component = 0; component < 3; component++)
		{
			float v1 = unit_clamp(registers[_register_v1][component]);
			float r0 = unit_clamp(registers[_register_r0][component]);
			float sum = ((settings & 0x40) ? 1.0f - v1 : v1) + ((settings & 0x20) ? 1.0f - r0 : r0);

			registers[_register_ef_product][component] = e[component] * f[component];
			registers[_register_v1r0_sum][component] = (settings & 0x80) ? unit_clamp(sum) : sum;
		}
		registers[_register_ef_product][3] = registers[_register_v1r0_sum][3] = 0.0f;
		final_input((const float (*)[4])registers, (final_abcd >> 24) & 0xff, FALSE, fa);
		final_input((const float (*)[4])registers, (final_abcd >> 16) & 0xff, FALSE, fb);
		final_input((const float (*)[4])registers, (final_abcd >> 8) & 0xff, FALSE, fc);
		final_input((const float (*)[4])registers, final_abcd & 0xff, FALSE, fd);
		final_input((const float (*)[4])registers, (final_efg >> 8) & 0xff, TRUE, fg);
		for (component = 0; component < 3; component++)
			result[component] = unit_clamp(fa[component] * fb[component] + (1.0f - fa[component]) * fc[component] + fd[component]);
		result[3] = unit_clamp(fg[0]);
	}
}

/* the inputs of a vertex, its textures given */
static void vertex_inputs(const struct retro_vertex *vertex, float *diffuse, float *specular)
{
	int component;

	for (component = 0; component < 4; component++)
	{
		diffuse[component] = vertex->diffuse[component] * (1.0f / 255.0f);
		specular[component] = vertex->specular[component] * (1.0f / 255.0f);
	}
}

/* the textures as the evaluation takes them: white where a unit samples
the stage (it multiplies its texture in), the stage's passthru coordinate
or white for a stage the units leave out (a cube map, a fifth texture) */
static void textures_white(float (*textures)[4])
{
	int stage, component;

	for (stage = 0; stage < 4; stage++)
		for (component = 0; component < 4; component++)
			textures[stage][component] = 1.0f;
}

static float color_difference(const float *a, const float *b)
{
	float difference = 0.0f;
	int component;

	for (component = 0; component < 4; component++)
		difference += a[component] > b[component] ? a[component] - b[component] : b[component] - a[component];
	return difference;
}

/* how a unit can give the stage's texture, judged at the draw's first
vertex: multiplied in, when the result changes with it while the other
textures are white (t0 * t1 * v0, the most); added, when it changes with it
only while the others are black (t0 + t1 + t2: the menu's stars, which
white textures saturate whatever one of them is); or not at all */
enum
{
	_stage_unused,
	_stage_modulate,
	_stage_add,
	/* a mask no unit can give: as if it were white */
	_stage_masked
};

/* the textures' values in the per-vertex evaluation (retro_pixel_vertex_colors):
white for a texture multiplied in (or one no unit gives), black for one added */
static float vertex_textures[4][4];

/* the averages of the stages' textures, and what the judged stage's neighbours
are taken for (neighbours_set) */
static float averages[4][4], neighbours[4][4];
/* a texture that is one color all over */
static BOOL flat[4];

/* what of the result a multiplied texture changes, a bit each */
enum
{
	_part_color = 1,
	_part_alpha = 2,
	/* the alpha falls as the texture's rises */
	_part_alpha_inverse = 4,
	/* the color is multiplied by the texture's alpha */
	_part_color_by_alpha = 8,
};

/* how a texture the color changes with is in it: each of its channels in its
own (its color), its alpha in all of them, or one channel in all of them (a
mask, such as a model's multipurpose map: no unit can do that, and its color
over the model's would be wrong) */
/* the judged stage white among its neighbours */
static void stage_only(float (*textures)[4], int stage)
{
	int component;

	memcpy(textures, neighbours, sizeof(neighbours));
	for (component = 0; component < 4; component++)
		textures[stage][component] = 1.0f;
}

static int color_part(const struct retro_vertex *vertex, int stage, const float *with)
{
	float diffuse[4], specular[4], textures[4][4], without[4];
	int off, component;
	BOOL changes = FALSE;

	vertex_inputs(vertex, diffuse, specular);
	for (off = 0; off < 3; off++)
	{
		stage_only(textures, stage);
		textures[stage][off] = 0.0f;
		combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, without);
		for (component = 0; component < 3; component++)
		{
			if (with[component] - without[component] < 0.004f && without[component] - with[component] < 0.004f)
				continue;
			if (component != off)
				return 0;
			changes = TRUE;
		}
	}
	if (changes)
		return _part_color;
	stage_only(textures, stage);
	textures[stage][3] = 0.0f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, without);
	return retro_gl_capabilities.env_combine && with[0] + with[1] + with[2] > without[0] + without[1] + without[2] ?
		_part_color | _part_color_by_alpha : 0;
}

static int stage_kind(const struct retro_vertex *vertex, int stage, int *parts)
{
	float diffuse[4], specular[4], textures[4][4], with[4], without[4];
	int other, component;

	vertex_inputs(vertex, diffuse, specular);
	stage_only(textures, stage);
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, with);
	for (component = 0; component < 4; component++)
		textures[stage][component] = 0.0f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, without);
	*parts = _part_color | _part_alpha;
	if (color_difference(with, without) > 0.004f)
	{
		float alpha = with[3] - without[3];

		with[3] = without[3];
		*parts = (color_difference(with, without) > 0.004f ? color_part(vertex, stage, with) : 0) |
			(alpha > 0.004f ? _part_alpha : alpha < -0.004f ? _part_alpha | _part_alpha_inverse : 0);
		return *parts ? _stage_modulate : _stage_masked;
	}
	/* (added: and the alpha has nothing of it, white or black) */
	*parts = _part_color;
	for (other = 0; other < 4; other++)
		for (component = 0; component < 4; component++)
			textures[other][component] = 0.0f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, without);
	for (component = 0; component < 4; component++)
		textures[stage][component] = 1.0f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, with);
	/* (a unit adds a color: noise that is only in the alpha is left out) */
	with[3] = without[3];
	return color_difference(with, without) > 0.004f ? _stage_add : _stage_unused;
}

const float *retro_pixel_texture_values(void)
{
	return vertex_textures[0];
}

unsigned long retro_pixel_textures(void)
{
	/* (a bit each: 1; and 16 bits on, neither 0 nor 1) */
	unsigned long bits = 0;
	int stage, component;

	for (stage = 0; stage < 4; stage++)
		for (component = 0; component < 4; component++)
			if (vertex_textures[stage][component] == 1.0f)
				bits |= 1UL << (stage * 4 + component);
			else if (vertex_textures[stage][component] != 0.0f)
				bits |= 0x10000UL << (stage * 4 + component);
	return bits;
}

void retro_pixel_vertex_colors(struct retro_vertex *vertices, unsigned long count)
{
	/* (the combiners' result for the last few inputs: within a draw the
	constants and textures are the same, and most of its vertices share a
	color, which saves running the combiners, slow on the processor, for
	each) */
	enum { REMEMBERED = 8 };
	struct
	{
		unsigned char diffuse[4], specular[4];
		float fog;
		unsigned char result[4];
	} remembered[REMEMBERED];
	unsigned long vertex, known = 0, next = 0;

	for (vertex = 0; vertex < count; vertex++)
	{
		struct retro_vertex *at = &vertices[vertex];
		float diffuse[4], specular[4], result[4];
		unsigned long index;
		int component;

		for (index = 0; index < known; index++)
		{
			if (!memcmp(remembered[index].diffuse, at->diffuse, 4) &&
				!memcmp(remembered[index].specular, at->specular, 4) && remembered[index].fog == at->fog)
				break;
		}
		if (index < known)
		{
			memcpy(at->diffuse, remembered[index].result, 4);
			continue;
		}
		index = next;
		next = (next + 1) % REMEMBERED;
		if (known < REMEMBERED)
			known++;
		memcpy(remembered[index].diffuse, at->diffuse, 4);
		memcpy(remembered[index].specular, at->specular, 4);
		remembered[index].fog = at->fog;
		vertex_inputs(at, diffuse, specular);
		combiners_run(diffuse, specular, at->fog, (const float (*)[4])vertex_textures, result);
		for (component = 0; component < 4; component++)
			at->diffuse[component] = (unsigned char)(result[component] * 255.0f + 0.5f);
		memcpy(remembered[index].result, at->diffuse, 4);
	}
}

/* ---------- the units */

static RGLint wrap_mode(DWORD address)
{
	switch (address)
	{
	case D3DTADDRESS_CLAMP:
	case D3DTADDRESS_BORDER:
	case D3DTADDRESS_CLAMPTOEDGE:
		return retro_gl_capabilities.edge_clamp ? RGL_CLAMP_TO_EDGE : RGL_CLAMP;
	default:
		return RGL_REPEAT;
	}
}

/* what each unit was last told: most draws ask for what the last one did, and
a driver works for every call it gets */
static struct
{
	RGLuint bound;
	signed char enabled;
	RGLint environment[10];
} units[4];
static int unit_selected = -1;

void retro_pixel_units_forget(void)
{
	memset(units, 0xff, sizeof(units));
	unit_selected = -1;
}

/* (a texture was bound to the selected unit by another) */
void retro_pixel_bound(RGLuint name)
{
	if (unit_selected >= 0)
		units[unit_selected].bound = name;
}

static void unit_select(int unit)
{
	if (unit == unit_selected)
		return;
	unit_selected = unit;
	if (RGL.rgl_glActiveTextureARB)
		RGL.rgl_glActiveTextureARB(RGL_TEXTURE0 + unit);
}

/* (of the unit selected) */
static void unit_enable(int enabled)
{
	if (units[unit_selected].enabled == enabled)
		return;
	units[unit_selected].enabled = (signed char)enabled;
	if (enabled)
		RGL.rgl_glEnable(RGL_TEXTURE_2D);
	else
		RGL.rgl_glDisable(RGL_TEXTURE_2D);
}

static void unit_bind(RGLuint name)
{
	if (units[unit_selected].bound == name)
		return;
	units[unit_selected].bound = name;
	RGL.rgl_glBindTexture(RGL_TEXTURE_2D, name);
}

static void unit_environment(RGLenum name, RGLint value)
{
	static const RGLenum names[10] = { RGL_TEXTURE_ENV_MODE, RGL_COMBINE_RGB, RGL_SOURCE0_RGB, RGL_OPERAND0_RGB,
		RGL_SOURCE1_RGB, RGL_RGB_SCALE, RGL_COMBINE_ALPHA, RGL_SOURCE0_ALPHA, RGL_OPERAND0_ALPHA, RGL_SOURCE1_ALPHA };
	int index;

	for (index = 0; names[index] != name; index++)
		;
	if (units[unit_selected].environment[index] == value)
		return;
	units[unit_selected].environment[index] = value;
	RGL.rgl_glTexEnvi(RGL_TEXTURE_ENV, name, value);
}

/* a unit's multiplication: of the parts the shader multiplies, by 1 or 2 */
static void unit_multiply(int unit, int parts, int scale)
{
	unit_select(unit);
	if (!retro_gl_capabilities.env_combine || (parts == (_part_color | _part_alpha) && scale == 1))
	{
		unit_environment(RGL_TEXTURE_ENV_MODE, RGL_MODULATE);
		return;
	}
	unit_environment(RGL_TEXTURE_ENV_MODE, RGL_COMBINE);
	unit_environment(RGL_COMBINE_RGB, parts & _part_color ? RGL_MODULATE : RGL_REPLACE);
	unit_environment(RGL_SOURCE0_RGB, parts & _part_color ? RGL_TEXTURE : RGL_PREVIOUS);
	unit_environment(RGL_OPERAND0_RGB, parts & _part_color_by_alpha ? RGL_SRC_ALPHA : RGL_SRC_COLOR);
	unit_environment(RGL_SOURCE1_RGB, RGL_PREVIOUS);
	unit_environment(RGL_RGB_SCALE, scale);
	unit_environment(RGL_COMBINE_ALPHA, parts & _part_alpha ? RGL_MODULATE : RGL_REPLACE);
	unit_environment(RGL_SOURCE0_ALPHA, parts & _part_alpha ? RGL_TEXTURE : RGL_PREVIOUS);
	unit_environment(RGL_OPERAND0_ALPHA,
		parts & _part_alpha_inverse ? RGL_ONE_MINUS_SRC_ALPHA : RGL_SRC_ALPHA);
	unit_environment(RGL_SOURCE1_ALPHA, RGL_PREVIOUS);
}

/* a unit's addition, the alpha multiplied: what GL_ADD is, spelled out, as
ATI's driver for Mac OS 9 draws GL_ADD's alpha wrong on the second unit */
static void unit_add(int parts)
{
	unit_environment(RGL_TEXTURE_ENV_MODE, RGL_COMBINE);
	unit_environment(RGL_COMBINE_RGB, RGL_ADD);
	unit_environment(RGL_SOURCE0_RGB, RGL_TEXTURE);
	unit_environment(RGL_OPERAND0_RGB, RGL_SRC_COLOR);
	unit_environment(RGL_SOURCE1_RGB, RGL_PREVIOUS);
	unit_environment(RGL_RGB_SCALE, 1);
	unit_environment(RGL_COMBINE_ALPHA, parts & _part_alpha ? RGL_MODULATE : RGL_REPLACE);
	unit_environment(RGL_SOURCE0_ALPHA, parts & _part_alpha ? RGL_TEXTURE : RGL_PREVIOUS);
	unit_environment(RGL_OPERAND0_ALPHA, RGL_SRC_ALPHA);
	unit_environment(RGL_SOURCE1_ALPHA, RGL_PREVIOUS);
}

/* how much brighter the shader is with its textures at half than its white
result times those halves, which is what the units draw: 1, 2 or 4 (the most a
unit gives) */
static int shader_scale(const struct retro_vertex *vertex, unsigned long stages)
{
	float diffuse[4], specular[4], textures[4][4], white[4], half[4], share = 1.0f, most = 0.0f;
	int stage, component;

	vertex_inputs(vertex, diffuse, specular);
	memcpy(textures, vertex_textures, sizeof(textures));
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, white);
	for (stage = 0; stage < 4; stage++)
	{
		if (!(stages & (1UL << stage)))
			continue;
		for (component = 0; component < 4; component++)
			textures[stage][component] = 0.5f;
		share *= 0.5f;
	}
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, half);
	for (component = 0; component < 3; component++)
	{
		if (white[component] > 0.02f && half[component] / (white[component] * share) > most)
			most = half[component] / (white[component] * share);
	}
	return most > 3.0f ? 4 : most > 1.5f ? 2 : 1;
}

/* what each texture was last told, by its name: a driver may make a texture
ready again when it is told anything (ATI's on Mac OS 9) */
static struct texture_told
{
	RGLint magnify, minify, wrap_s, wrap_t;
} told[4096];

void retro_pixel_texture_gone(RGLuint name)
{
	int unit;

	for (unit = 0; unit < 4; unit++)
		if (units[unit].bound == name)
			units[unit].bound = (RGLuint)-1;
	if (name < sizeof(told) / sizeof(told[0]))
		memset(&told[name], 0, sizeof(told[name]));
}

static void unit_texture(int unit, int stage, const struct retro_texture *texture)
{
	const DWORD *state = D3D__TextureState[stage];
	BOOL linear = state[D3DTSS_MAGFILTER] != D3DTEXF_POINT;
	BOOL mip = state[D3DTSS_MIPFILTER] != D3DTEXF_NONE && texture->has_mipmaps;

	RGLint magnify = linear ? RGL_LINEAR : RGL_NEAREST;
	RGLint minify = !mip ? magnify :
		state[D3DTSS_MIPFILTER] == D3DTEXF_POINT ? (linear ? RGL_LINEAR_MIPMAP_NEAREST : RGL_NEAREST_MIPMAP_NEAREST) :
		(linear ? RGL_LINEAR_MIPMAP_LINEAR : RGL_NEAREST_MIPMAP_LINEAR);
	RGLint wrap_s = wrap_mode(state[D3DTSS_ADDRESSU]), wrap_t = wrap_mode(state[D3DTSS_ADDRESSV]);
	struct texture_told *last;

	unit_select(unit);
	unit_enable(TRUE);
	unit_bind(texture->name);
	last = texture->name < sizeof(told) / sizeof(told[0]) ? &told[texture->name] : NULL;
	if (!last || last->magnify != magnify)
		RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_MAG_FILTER, magnify);
	if (!last || last->minify != minify)
		RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_MIN_FILTER, minify);
	if (!last || last->wrap_s != wrap_s)
		RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_WRAP_S, wrap_s);
	if (!last || last->wrap_t != wrap_t)
		RGL.rgl_glTexParameteri(RGL_TEXTURE_2D, RGL_TEXTURE_WRAP_T, wrap_t);
	if (last)
	{
		last->magnify = magnify;
		last->minify = minify;
		last->wrap_s = wrap_s;
		last->wrap_t = wrap_t;
	}
}

/* what the units can do for a shader (stage_kind, shader_scale) is asked a dozen
runs of the combiners at each draw, and most draws ask what another has: the
answers, by all that they come from */
struct judgement
{
	unsigned long shader;
	DWORD constants[19];
	/* the stages' textures that no unit draws, their average color */
	unsigned char averages[4][4];
	unsigned char diffuse[4], specular[4];
	unsigned char fog, used;
	signed char kinds[D3DTSS_MAXSTAGES];
	unsigned char parts[D3DTSS_MAXSTAGES];
	float textures[4][4];
};

/* a color's bytes in coarse steps (nothing and all apart): what fades or
glows from frame to frame is judged once a step */
static DWORD coarse(DWORD color)
{
	static unsigned char steps[256];
	int index;

	if (!steps[255])
		for (index = 1; index < 256; index++)
			steps[index] = (unsigned char)(index == 255 ? 7 : 1 + index / 43);
	return (DWORD)steps[color >> 24 & 0xff] << 24 | (DWORD)steps[color >> 16 & 0xff] << 16 |
		(DWORD)steps[color >> 8 & 0xff] << 8 | steps[color & 0xff];
}

/* nothing, something and all: what a texture does is judged with these, as
it does the same at any brightness between, and the combiners run on the processor
only for the first draw of each kind */
static DWORD plain(DWORD color)
{
	DWORD result = 0;
	int shift;

	for (shift = 0; shift < 32; shift += 8)
	{
		DWORD byte = color >> shift & 0xff;

		result |= (byte == 0 ? 0 : byte == 0xff ? 0xff : 0x99) << shift;
	}
	return result;
}

/* what the stages beside the judged one are taken for: white, or their
averages, but never so dark that they hide it. What is never drawn as a
texture is its average in both */
static void neighbours_set(const struct judgement *key, BOOL white)
{
	int stage, index;

	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
	{
		BOOL drawn = ((D3D__RenderState[D3DRS_PSTEXTUREMODES] >> (stage * 5)) & 0x1f) == _mode_project2d;

		for (index = 0; index < 4; index++)
		{
			float average = (float)key->averages[stage][index] / 255.0f;

			neighbours[stage][index] = !drawn ? average : white ? 1.0f : average < 0.25f ? 0.25f : average;
		}
	}
}

/* the shader's color is all white with its textures so */
static BOOL neighbours_white(const struct retro_vertex *vertex)
{
	float diffuse[4], specular[4], color[4];

	vertex_inputs(vertex, diffuse, specular);
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])neighbours, color);
	return color[0] > 0.99f && color[1] > 0.99f && color[2] > 0.99f;
}

/* a texture's color changes the result while the mask's alpha is so */
static BOOL shows_with(const struct retro_vertex *vertex, int stage, int mask, float alpha)
{
	float diffuse[4], specular[4], textures[4][4], with[4], without[4];

	vertex_inputs(vertex, diffuse, specular);
	memcpy(textures, neighbours, sizeof(textures));
	textures[mask][3] = alpha;
	textures[stage][0] = textures[stage][1] = textures[stage][2] = 0.5f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, with);
	textures[stage][0] = textures[stage][1] = textures[stage][2] = 0.0f;
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, without);
	with[3] = without[3];
	return color_difference(with, without) > 0.004f;
}

/* two textures of which a third's alpha takes one or the other (the sand and
the grass of a ground): the units would multiply both, so only the one that
most of the mask takes is drawn, everywhere. Which they are is the shader's
alone: found once for each, which takes some hundred runs */
struct blend
{
	unsigned long shader;
	unsigned char known, blends, one, other, mask;
};

static const struct blend *blend_find(const struct retro_vertex *vertex, unsigned long shader)
{
	enum { COUNT = 256 };
	static struct blend blends[COUNT];
	struct blend *blend = &blends[(shader ^ shader >> 16) % COUNT];
	int mask, one, other;

	if (blend->known && blend->shader == shader)
		return blend;
	memset(blend, 0, sizeof(*blend));
	blend->shader = shader;
	blend->known = TRUE;
	for (mask = 0; mask < D3DTSS_MAXSTAGES && !blend->blends; mask++)
	{
		BOOL with_white[4], with_black[4];

		for (one = 0; one < D3DTSS_MAXSTAGES; one++)
		{
			with_white[one] = shows_with(vertex, one, mask, 1.0f);
			with_black[one] = shows_with(vertex, one, mask, 0.0f);
		}
		for (one = 0; one < D3DTSS_MAXSTAGES && !blend->blends; one++)
		{
			for (other = 0; other < D3DTSS_MAXSTAGES && !blend->blends; other++)
			{
				if (with_white[one] && !with_black[one] && !with_white[other] && with_black[other])
				{
					blend->blends = TRUE;
					blend->one = (unsigned char)one;
					blend->other = (unsigned char)other;
					blend->mask = (unsigned char)mask;
				}
			}
		}
	}
	return blend;
}

static void judge_blends(const struct retro_vertex *vertex, const struct judgement *key, struct judgement *found)
{
	const struct blend *blend;
	int stage, colored = 0;
	float taken;

	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
		colored += found->kinds[stage] == _stage_modulate && found->parts[stage] & _part_color;
	if (colored < 2)
		return;
	neighbours_set(key, FALSE);
	blend = blend_find(vertex, key->shader);
	if (!blend->blends || found->kinds[blend->one] != _stage_modulate || !(found->parts[blend->one] & _part_color) ||
		found->kinds[blend->other] != _stage_modulate || !(found->parts[blend->other] & _part_color))
	{
		return;
	}
	taken = averages[blend->mask][3] >= 0.5f ? 1.0f : 0.0f;
	found->kinds[taken > 0.0f ? blend->other : blend->one] = _stage_unused;
	found->textures[blend->mask][3] = taken;
}

/* the combiners' constants from these, those there put aside */
static void constants_swap(const DWORD *constants, DWORD *aside)
{
	static const int others[3] = { D3DRS_PSFINALCOMBINERCONSTANT0, D3DRS_PSFINALCOMBINERCONSTANT1, D3DRS_FOGCOLOR };
	DWORD *state = D3D__RenderState;
	int index;

	for (index = 0; index < 19; index++)
	{
		DWORD *at = &state[index < 8 ? D3DRS_PSCONSTANT0_0 + index : index < 16 ? D3DRS_PSCONSTANT1_0 + index - 8 :
			others[index - 16]];

		if (aside)
			aside[index] = *at;
		*at = constants[index];
	}
}

/* plain, of a constant that is mostly the last draw's */
static DWORD plain_constant(int index, DWORD color)
{
	static struct { DWORD color, plain; } last[19];

	if (last[index].color != color)
	{
		last[index].color = color;
		last[index].plain = plain(color);
	}
	return last[index].plain;
}

static BOOL judgements_forgotten;

/* what was judged goes, as another detail is judged otherwise */
void retro_pixel_forget(void)
{
	judgements_forgotten = TRUE;
}

static struct judgement *judgement_find(const struct retro_vertex *vertex, unsigned long registers)
{
	enum { COUNT = 1024, WAYS = 4 };
	static unsigned next;
	static struct judgement judgements[COUNT];
	const DWORD *state = D3D__RenderState;
	struct judgement key, *found;
	struct retro_vertex canonical = *vertex;
	DWORD constants[19];
	unsigned long hash;
	int index, stage, look, added = 0, now = 0;
	BOOL kept = FALSE, hidden;

	if (judgements_forgotten)
	{
		memset(judgements, 0, sizeof(judgements));
		judgements_forgotten = FALSE;
	}
	memset(&key, 0, sizeof(key));
	key.shader = retro_pixel_hash();
	for (index = 0; index < 8; index++)
	{
		key.constants[index] = plain_constant(index, state[D3DRS_PSCONSTANT0_0 + index]);
		key.constants[8 + index] = plain_constant(8 + index, state[D3DRS_PSCONSTANT1_0 + index]);
	}
	key.constants[16] = plain_constant(16, state[D3DRS_PSFINALCOMBINERCONSTANT0]);
	key.constants[17] = plain_constant(17, state[D3DRS_PSFINALCOMBINERCONSTANT1]);
	key.constants[18] = plain_constant(18, state[D3DRS_FOGCOLOR]);
	for (index = 0; index < 4; index++)
	{
		key.diffuse[index] = (unsigned char)plain(vertex->diffuse[index]);
		key.specular[index] = (unsigned char)plain(vertex->specular[index]);
		/* (what is blended fades: the first of a cloud of dust has gone when
		the rest is still seen, and its nothing would say that the texture
		does nothing) */
		if (index == 3 && !key.diffuse[index] && state[D3DRS_ALPHABLENDENABLE])
			key.diffuse[index] = 0x99;
	}
	key.fog = (unsigned char)plain((DWORD)(unit_clamp(vertex->fog) * 255.0f));
	memcpy(canonical.diffuse, key.diffuse, sizeof(canonical.diffuse));
	memcpy(canonical.specular, key.specular, sizeof(canonical.specular));
	canonical.fog = (float)key.fog / 255.0f;
	vertex = &canonical;
	/* a texture that no unit draws has one color, its average: one of a kind
	that OpenGL 1.1 has not (a cube map, what a bump map moves), or one too
	many for the units, such as the mask of where a model shines and glows */
	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
	{
		DWORD mode = (state[D3DRS_PSTEXTUREMODES] >> (stage * 5)) & 0x1f;
		float average[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

		flat[stage] = FALSE;
		if (registers & (1UL << (_register_t0 + stage)) && mode != _mode_none && mode != _mode_passthru && mode != _mode_clip_plane && mode != _mode_dot_st && mode != _mode_dot_product)
			flat[stage] = retro_texture_average(retro_device_texture(stage), retro_device_palette(stage), average);
		/* (at low detail no model mirrors its surroundings: then what a mirror
		would need of each vertex is not worked out either) */
		if (mode == _mode_cube_map && state[D3DRS_PSFINALCOMBINERINPUTSABCD] == 0x340f010d && retro_detail() < 1)
			memset(average, 0, sizeof(average));
		/* (the same noise twice, of which a plasma takes the difference:
		twice its average would be the plasma at its brightest, everywhere) */
		for (index = 0; index < stage; index++)
		{
			const D3DBaseTexture *one = retro_device_texture(index), *other = retro_device_texture(stage);
			int component;

			if (!one || !other || one->Data != other->Data || one->Format != other->Format || !(registers & (1UL << (_register_t0 + index))))
				continue;
			for (component = 0; component < 4; component++)
			{
				averages[index][component] = unit_clamp(average[component] + 0.1f);
				average[component] = unit_clamp(average[component] - 0.1f);
			}
			break;
		}
		memcpy(averages[stage], average, sizeof(average));
	}
	/* (in 16 steps, as the answers are kept by it) */
	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
		for (index = 0; index < 4; index++)
			key.averages[stage][index] = (unsigned char)((int)(averages[stage][index] * 15.0f + 0.5f) * 17);
	key.used = TRUE;
	hash = key.shader;
	for (index = 0; index < 19; index++)
		hash = (hash ^ key.constants[index]) * 16777619UL;
	hash = (hash ^ (key.diffuse[0] | key.diffuse[1] << 8 | key.diffuse[2] << 16 | (unsigned long)key.diffuse[3] << 24)) *
		16777619UL;
	hash = (hash ^ (key.specular[0] | key.specular[1] << 8 | key.specular[2] << 16)) * 16777619UL;
	hash = (hash ^ key.fog) * 16777619UL;
	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
		hash = (hash ^ (key.averages[stage][0] | key.averages[stage][1] << 8 | key.averages[stage][2] << 16 |
			(unsigned long)key.averages[stage][3] << 24)) * 16777619UL;
	/* (four places for each: with one, two draws of every frame that shared
	it were judged again every frame) */
	found = &judgements[(hash ^ hash >> 16) % (COUNT / WAYS) * WAYS];
	for (index = 0; index < WAYS; index++)
		if (!memcmp(&found[index], &key, offsetof(struct judgement, kinds)))
			return &found[index];
	found += next++ % WAYS;
	*found = key;
	retro_pixel_statistics.judged++;
	constants_swap(key.constants, constants);
	textures_white(found->textures);
	for (look = 0; look < 2 && (!kept || hidden); look++)
	{
		hidden = FALSE;
		/* (white neighbours can hide every texture: a model that all shines
		and glows is white whatever it has on it, but for its alpha and for
		what darkens the whole. Then their averages) */
		neighbours_set(&key, look == 0);
		/* (what is added stays so, and is black to the others: a sky's blue
		hides its stars) */
		for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
			if (added & 1 << stage)
				memset(neighbours[stage], 0, sizeof(neighbours[stage]));
		for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
		{
			DWORD mode = (state[D3DRS_PSTEXTUREMODES] >> (stage * 5)) & 0x1f;
			int parts = 0, component;
			BOOL drawn;

			if (added & 1 << stage)
				continue;
			for (component = 0; component < 4; component++)
				found->textures[stage][component] = 1.0f;
			found->kinds[stage] = _stage_unused;
			if (!(registers & (1UL << (_register_t0 + stage))) || mode != _mode_project2d)
				continue;
			found->kinds[stage] = (signed char)stage_kind(vertex, stage, &parts);
			found->parts[stage] = (unsigned char)parts;
			drawn = (found->kinds[stage] == _stage_modulate && parts & _part_color) || found->kinds[stage] == _stage_add;
			kept |= drawn;
			hidden |= look == 0 && !drawn && neighbours_white(vertex);
			if (found->kinds[stage] == _stage_add)
				now |= 1 << stage;
			if (found->kinds[stage] == _stage_add && !retro_gl_capabilities.env_add)
				found->kinds[stage] = _stage_unused;
			/* (an added texture is black in the vertices' color, given by a unit
			or, when none is left, left out) */
			if (found->kinds[stage] == _stage_add || found->kinds[stage] == _stage_unused)
			{
				for (component = 0; component < 4; component++)
					found->textures[stage][component] = 0.0f;
			}
			else if ((parts & _part_alpha_inverse) && retro_gl_capabilities.env_combine)
				found->textures[stage][3] = 0.0f;
		}
		added = now;
	}
	judge_blends(vertex, &key, found);
	constants_swap(constants, NULL);
	return found;
}

/* shader_scale, kept: it goes by how bright the draw is, in coarse steps */
static int scale_find(const struct judgement *judged, const struct retro_vertex *vertex, unsigned long stages)
{
	enum { COUNT = 1024, WAYS = 4 };
	static struct { unsigned long hash; int scale; } kept[COUNT];
	static unsigned next;
	const DWORD *state = D3D__RenderState;
	unsigned long hash = (2166136261UL ^ judged->shader) * 16777619UL;
	int index, way;

	hash = (hash ^ stages) * 16777619UL;
	for (index = 0; index < 8; index++)
		hash = ((hash ^ coarse(state[D3DRS_PSCONSTANT0_0 + index])) * 16777619UL ^
			coarse(state[D3DRS_PSCONSTANT1_0 + index])) * 16777619UL;
	for (index = 0; index < 4; index++)
		hash = (hash ^ (coarse(vertex->diffuse[index]) | coarse(vertex->specular[index]) << 8 |
			(unsigned long)judged->averages[index][0] << 16)) * 16777619UL;
	hash |= 1;
	index = (int)((hash ^ hash >> 16) >> 1 & (COUNT / WAYS - 1)) * WAYS;
	for (way = 0; way < WAYS; way++)
		if (kept[index + way].hash == hash)
			return kept[index + way].scale;
	index += next++ % WAYS;
	kept[index].hash = hash;
	kept[index].scale = shader_scale(vertex, stages);
	return kept[index].scale;
}

int retro_pixel_prepare(struct retro_pixel_setup *setup, const struct retro_vertex *first_vertex)
{
	unsigned long registers = shader_registers();
	struct judgement *judged;
	int stage, unit = 0, pass, scaled_unit = -1, kept = 0, place, targets = 0, others = 0, multiplied = 0, scale = 1;
	unsigned long scaled_stages = 0;

	shader_log(registers);
	/* (what is only drawn from what the game drew into textures, such as the
	sun's rays, is not there) */
	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
	{
		if (registers & (1UL << (_register_t0 + stage)) && retro_device_texture(stage))
		{
			if (retro_device_is_render_target(retro_device_texture(stage)->Data))
				targets++;
			else
				others++;
		}
	}
	if (targets && !others)
		return FALSE;
	memset(setup, 0, sizeof(*setup));
	setup->unit_stage[0] = setup->unit_stage[1] = setup->unit_stage[2] = setup->unit_stage[3] = -1;
	judged = judgement_find(first_vertex, registers);
	memcpy(vertex_textures, averages, sizeof(vertex_textures));
	/* (the textures multiplied in first, into the vertices' color, then the
	added ones: base * t0 + t1 + t2) */
	for (stage = 0; stage < D3DTSS_MAXSTAGES; stage++)
	{
		/* (a unit is kept for what is added, where it is more than a faint
		glow: a sky is its stars, times a noise, and then its blue) */
		if (judged->kinds[stage] == _stage_add && !flat[stage] && averages[stage][0] + averages[stage][1] + averages[stage][2] > 0.15f &&
			retro_gl_capabilities.texture_units > 1)
			kept = 1;
	}
	for (pass = _stage_modulate; pass <= _stage_add; pass++)
	{
		int units = retro_gl_capabilities.texture_units - (pass == _stage_modulate ? kept : 0);

		for (place = 0; place < 2 * D3DTSS_MAXSTAGES && unit < units; place++)
		{
			struct retro_texture texture;
			BOOL dark;

			/* (a texture mostly black before the others: its average, in its
			place, would leave nothing of what it is multiplied with) */
			stage = place % D3DTSS_MAXSTAGES;
			dark = averages[stage][0] + averages[stage][1] + averages[stage][2] < 0.3f;
			if (judged->kinds[stage] != pass || dark != (place < D3DTSS_MAXSTAGES))
				continue;
			/* (one color all over is in the vertices' color already: a unit
			is for a texture with something on it. But not what only the alpha
			is multiplied by, a bump map mostly: its color is a direction) */
			if (flat[stage] && judged->parts[stage] & _part_color && retro_gl_capabilities.env_combine)
				continue;
			if (!retro_texture_get(retro_device_texture(stage), retro_device_palette(stage), &texture))
			{
				/* (what the game drew into a texture is not there: not a
				white square in its place) */
				if (retro_device_texture(stage) && retro_device_is_render_target(retro_device_texture(stage)->Data))
					return FALSE;
				continue;
			}
			unit_texture(unit, stage, &texture);
			if (pass == _stage_add && retro_gl_capabilities.env_combine)
				unit_add(judged->parts[stage]);
			else if (pass == _stage_add)
				unit_environment(RGL_TEXTURE_ENV_MODE, RGL_ADD);
			memcpy(vertex_textures[stage], judged->textures[stage], sizeof(vertex_textures[stage]));
			setup->unit_stage[unit] = stage;
			setup->texture_scale[unit][0] = texture.coordinate_scale[0];
			setup->texture_scale[unit][1] = texture.coordinate_scale[1];
			if (pass == _stage_modulate)
			{
				multiplied = unit + 1;
				if (judged->parts[stage] & _part_color)
				{
					scaled_stages |= 1UL << stage;
					scaled_unit = unit;
				}
			}
			unit++;
		}
	}
	setup->units = unit;
	if (scaled_unit >= 0 && retro_gl_capabilities.env_combine)
		scale = scale_find(judged, first_vertex, scaled_stages);
	for (stage = 0; stage < multiplied; stage++)
		unit_multiply(stage, judged->parts[setup->unit_stage[stage]], stage == scaled_unit ? scale : 1);
	/* (the units the draw leaves out, off) */
	for (stage = unit; stage < retro_gl_capabilities.texture_units; stage++)
	{
		unit_select(stage);
		unit_enable(FALSE);
	}
	unit_select(0);
	setup->diffuse = TRUE;
	setup->passes = 1;
	return TRUE;
}

void retro_pixel_meter(const struct retro_vertex *vertex, float order, float *result)
{
	float diffuse[4], specular[4], textures[4][4];

	memset(textures, 0, sizeof(textures));
	textures[0][0] = textures[0][1] = textures[0][2] = order;
	textures[0][3] = 1.0f;
	vertex_inputs(vertex, diffuse, specular);
	combiners_run(diffuse, specular, vertex->fog, (const float (*)[4])textures, result);
}

void retro_pixel_bind_plain(RGLuint name)
{
	int unit;

	for (unit = 1; unit < retro_gl_capabilities.texture_units; unit++)
	{
		unit_select(unit);
		unit_enable(FALSE);
	}
	unit_select(0);
	unit_enable(TRUE);
	unit_bind(name);
	unit_environment(RGL_TEXTURE_ENV_MODE, RGL_MODULATE);
}
