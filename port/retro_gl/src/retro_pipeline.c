/*
RETRO_PIPELINE.C

Vertex programs and register combiners compiled together. What a draw needs
of each vertex is its position, the coordinates of the textures the units
sample and one color, which the combiners make of the program's outputs
(retro_pixel.c). So the two are put into one graph of scalar operations, from
those results back: what they do not depend on is never computed (fog no
shader reads, coordinates no unit samples, the screen-space position), and
what depends on no vertex (most of a program is matrices and tints) is
computed once a draw. Constants that are zero are taken out as such, in a
pipeline of their own: a light that is not there is a color of zero, and with
it all that the light would take.

The rest runs on each vertex: as PowerPC code made here, where that is the
processor, or a batch of vertices at a time, one operation over all of them,
anywhere. HALO_RETRO_CHECK=1 runs both and compares.

A pipeline is kept for each vertex program, combiner setting and vertex
layout met. retro_vertex.c and retro_pixel.c still have the plain forms of
both, which judge a draw's first vertex.
*/

#include "retro_internal.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if (defined(__powerpc__) || defined(__ppc__) || defined(__PPC__) || defined(macintosh)) && !defined(__powerpc64__)
#define PIPELINE_POWERPC 1
#endif

/* ---------- the graph */

enum
{
	_op_literal,
	/* leaves of a draw: c[], the combiners' constants, the attributes no
	stream gives */
	_op_constant, _op_shader_constant, _op_attribute,
	/* a component of a stream's element, as a number */
	_op_input,
	_op_add, _op_subtract, _op_multiply, _op_divide,
	/* a * b + c, a * b - c, c - a * b */
	_op_multiply_add, _op_multiply_subtract, _op_subtract_multiply,
	_op_negate, _op_absolute, _op_minimum, _op_maximum,
	/* a >= 0 ? b : c */
	_op_select,
	/* 1 / sqrt(a), roughly: two steps of Newton's follow it */
	_op_reciprocal_root,
	/* a0 (a in range already), and c[a0 + n] */
	_op_address, _op_relative,
	/* seldom: these stay out of the PowerPC code */
	_op_floor, _op_exponent, _op_logarithm, _op_log_exponent, _op_log_mantissa, _op_power,
};

enum
{
	MAXIMUM_NODES = 3072,
	MAXIMUM_OUTPUTS = 24,
	MAXIMUM_PIPELINES = 1024,
	PIPELINE_BUCKETS = 256,
	HASH_SIZE = 4096,
	BATCH = 32,
};

/* (instead of the stages wanted) */
#define STAGES_JUDGE 0x80000000UL

struct node
{
	unsigned char op;
	/* the same for every vertex */
	unsigned char uniform;
	short a, b, c;
	short index;
	float literal;
	/* what the value lies between (combiners clamp a lot, seldom for need) */
	float low, high;
};

/* the combiners' constants, as the draw's state has them */
enum
{
	_shader_constant_c0 = 0,
	_shader_constant_c1 = 8,
	_shader_constant_final0 = 16,
	_shader_constant_final1 = 17,
	_shader_constant_fog = 18,
	/* the textures that no unit draws */
	_shader_constant_texture0 = 19,
	SHADER_CONSTANT_COUNT = 23,
};

/* where a result goes in struct retro_vertex */
struct output
{
	short node;
	unsigned short offset;
	/* a color's byte: the node's value is it, plus a half */
	unsigned char byte;
};

/* an operation of a finished pipeline: its operands are places (uniforms
first, then the vertex's) */
struct operation
{
	unsigned char op;
	unsigned char type;
	short result, a, b, c;
	short index;
	float literal;
};

struct pipeline_key
{
	const struct retro_vertex_program *program;
	unsigned long program_id;
	unsigned long shader;
	/* the textures' values in the combiners, a bit each (0 or 1, or 16 bits
	on, another, which each draw gives), and the
	stages whose coordinates are wanted */
	unsigned long textures;
	unsigned long stages;
	/* the elements a stream gives, and the streams' strides */
	unsigned long elements;
	/* the vertices are listed */
	unsigned long listed;
	/* the components of c[] that are zero, hashed twice */
	unsigned long zeros[2];
	unsigned long strides;
	unsigned long layout;
	/* the attributes' numbers that are nothing and one */
	unsigned long attribute_zeros[2], attribute_ones[2];
};

struct pipeline
{
	struct pipeline *next;
	struct pipeline_key key;
	/* once a draw: uniform_count operations, whose results are places 0 on */
	struct operation *uniform_operations;
	short uniform_count;
	/* for each vertex */
	struct operation *operations;
	short operation_count;
	short place_count;
	struct output outputs[MAXIMUM_OUTPUTS];
	short output_count;
	struct retro_pipeline_result result;
	/* color places when the color is the draw's (result.color_uniform) */
	short color[4];
	/* the PowerPC code, or NULL */
	void *code;
	unsigned long code_generation;
	/* when it last ran, in runs of any (pipelines_clear) */
	unsigned long used;
	/* too large: the plain forms do it */
	BOOL failed;
};

static struct
{
	struct node nodes[MAXIMUM_NODES];
	int count;
	short hash[HASH_SIZE];
	short chain[MAXIMUM_NODES];
	BOOL full;
} graph;

static struct pipeline *buckets[PIPELINE_BUCKETS];
static unsigned long pipeline_count;
static unsigned long pipeline_runs;

/* ---------- building it */

static int node_new(int op, int a, int b, int c, int index, float literal, float low, float high)
{
	unsigned long hash;
	union { float f; unsigned int u; } bits;
	struct node *node;
	int at;

	bits.f = literal;
	hash = ((unsigned long)op * 31 + (unsigned long)a * 257 + (unsigned long)b * 4099 + (unsigned long)c * 65537 +
		(unsigned long)index * 131 + bits.u * 7 + (bits.u >> 16)) % HASH_SIZE;
	for (at = graph.hash[hash]; at >= 0; at = graph.chain[at])
	{
		node = &graph.nodes[at];
		if (node->op == op && node->a == a && node->b == b && node->c == c && node->index == index &&
			!memcmp(&node->literal, &literal, sizeof(literal)))
			return at;
	}
	if (graph.count == MAXIMUM_NODES)
	{
		graph.full = TRUE;
		return 0;
	}
	at = graph.count++;
	node = &graph.nodes[at];
	node->op = (unsigned char)op;
	node->a = (short)a;
	node->b = (short)b;
	node->c = (short)c;
	node->index = (short)index;
	node->literal = literal;
	node->low = low;
	node->high = high;
	if (op <= _op_attribute)
		node->uniform = TRUE;
	else if (op == _op_input)
		node->uniform = FALSE;
	else
	{
		node->uniform = (a < 0 || graph.nodes[a].uniform) && (b < 0 || graph.nodes[b].uniform) &&
			(c < 0 || graph.nodes[c].uniform);
	}
	graph.chain[at] = graph.hash[hash];
	graph.hash[hash] = (short)at;
	return at;
}

#define UNBOUNDED 1.0e30f

static int literal(float value)
{
	return node_new(_op_literal, -1, -1, -1, 0, value, value, value);
}

static BOOL is_literal(int node, float value)
{
	return graph.nodes[node].op == _op_literal && graph.nodes[node].literal == value;
}

static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }

static int negate(int a)
{
	const struct node *node = &graph.nodes[a];

	if (node->op == _op_literal)
		return literal(-node->literal);
	if (node->op == _op_negate)
		return node->a;
	if (node->op == _op_subtract)
		return node_new(_op_subtract, node->b, node->a, -1, 0, 0.0f, -node->high, -node->low);
	return node_new(_op_negate, a, -1, -1, 0, 0.0f, -node->high, -node->low);
}

static int subtract(int a, int b);

static int add(int a, int b)
{
	const struct node *x = &graph.nodes[a], *y = &graph.nodes[b];

	if (is_literal(a, 0.0f))
		return b;
	if (is_literal(b, 0.0f))
		return a;
	if (x->op == _op_literal && y->op == _op_literal)
		return literal(x->literal + y->literal);
	if (y->op == _op_negate)
		return subtract(a, y->a);
	if (x->op == _op_negate)
		return subtract(b, x->a);
	if (a > b)
		return add(b, a);
	return node_new(_op_add, a, b, -1, 0, 0.0f, most(x->low + y->low, -UNBOUNDED), least(x->high + y->high, UNBOUNDED));
}

static int subtract(int a, int b)
{
	const struct node *x = &graph.nodes[a], *y = &graph.nodes[b];

	if (is_literal(b, 0.0f))
		return a;
	if (is_literal(a, 0.0f))
		return negate(b);
	if (a == b)
		return literal(0.0f);
	if (x->op == _op_literal && y->op == _op_literal)
		return literal(x->literal - y->literal);
	if (y->op == _op_negate)
		return add(a, y->a);
	return node_new(_op_subtract, a, b, -1, 0, 0.0f, most(x->low - y->high, -UNBOUNDED),
		least(x->high - y->low, UNBOUNDED));
}

/* (nothing times anything is nothing, as on the NV2A) */
static int multiply(int a, int b)
{
	const struct node *x = &graph.nodes[a], *y = &graph.nodes[b];
	float corners[4], low, high;
	int index;

	if (is_literal(a, 0.0f) || is_literal(b, 0.0f))
		return literal(0.0f);
	if (is_literal(a, 1.0f))
		return b;
	if (is_literal(b, 1.0f))
		return a;
	if (is_literal(a, -1.0f))
		return negate(b);
	if (is_literal(b, -1.0f))
		return negate(a);
	if (x->op == _op_literal && y->op == _op_literal)
		return literal(x->literal * y->literal);
	if (x->op == _op_negate && y->op == _op_negate)
		return multiply(x->a, y->a);
	if (x->op == _op_negate)
		return negate(multiply(x->a, b));
	if (y->op == _op_negate)
		return negate(multiply(a, y->a));
	if (a > b)
		return multiply(b, a);
	if (x->low <= -UNBOUNDED || y->low <= -UNBOUNDED || x->high >= UNBOUNDED || y->high >= UNBOUNDED)
	{
		low = x->low >= 0.0f && y->low >= 0.0f ? 0.0f : -UNBOUNDED;
		high = UNBOUNDED;
	}
	else
	{
		corners[0] = x->low * y->low;
		corners[1] = x->low * y->high;
		corners[2] = x->high * y->low;
		corners[3] = x->high * y->high;
		low = high = corners[0];
		for (index = 1; index < 4; index++)
		{
			low = least(low, corners[index]);
			high = most(high, corners[index]);
		}
	}
	if (a == b && low < 0.0f)
		low = 0.0f;
	return node_new(_op_multiply, a, b, -1, 0, 0.0f, low, high);
}

static int minimum(int a, int b)
{
	const struct node *x = &graph.nodes[a], *y = &graph.nodes[b];

	if (x->high <= y->low)
		return a;
	if (y->high <= x->low)
		return b;
	return node_new(_op_minimum, a, b, -1, 0, 0.0f, least(x->low, y->low), least(x->high, y->high));
}

static int maximum(int a, int b)
{
	const struct node *x = &graph.nodes[a], *y = &graph.nodes[b];

	if (x->low >= y->high)
		return a;
	if (y->low >= x->high)
		return b;
	return node_new(_op_maximum, a, b, -1, 0, 0.0f, most(x->low, y->low), most(x->high, y->high));
}

static int clamp(int a, float low, float high)
{
	return minimum(maximum(a, literal(low)), literal(high));
}

static int choose(int test, int positive, int negative)
{
	const struct node *node = &graph.nodes[test];

	if (positive == negative || node->low >= 0.0f)
		return positive;
	if (node->high < 0.0f)
		return negative;
	return node_new(_op_select, test, positive, negative, 0, 0.0f,
		least(graph.nodes[positive].low, graph.nodes[negative].low),
		most(graph.nodes[positive].high, graph.nodes[negative].high));
}

static int divide(int a, int b)
{
	if (graph.nodes[a].op == _op_literal && graph.nodes[b].op == _op_literal && graph.nodes[b].literal != 0.0f)
		return literal(graph.nodes[a].literal / graph.nodes[b].literal);
	return node_new(_op_divide, a, b, -1, 0, 0.0f, -UNBOUNDED, UNBOUNDED);
}

static int function(int op, int a, int b)
{
	return node_new(op, a, b, -1, 0, 0.0f, -UNBOUNDED, UNBOUNDED);
}

static int absolute(int a)
{
	return graph.nodes[a].low >= 0.0f ? a : node_new(_op_absolute, a, -1, -1, 0, 0.0f, 0.0f, UNBOUNDED);
}

static int leaf(int op, int index, float low, float high)
{
	return node_new(op, -1, -1, -1, index, 0.0f, low, high);
}

/* ---------- the vertex program in it */

static int element_component(const struct retro_vertex_program *program, int element, int component)
{
	int type = program->elements[element].type;
	int count, value;

	switch (type)
	{
	case D3DVSDT_FLOAT1: case D3DVSDT_SHORT1: case D3DVSDT_NORMSHORT1: case D3DVSDT_PBYTE1: count = 1; break;
	case D3DVSDT_FLOAT2: case D3DVSDT_SHORT2: case D3DVSDT_NORMSHORT2: case D3DVSDT_PBYTE2: count = 2; break;
	case D3DVSDT_FLOAT3: case D3DVSDT_SHORT3: case D3DVSDT_NORMSHORT3: case D3DVSDT_PBYTE3:
	case D3DVSDT_FLOAT2H: case D3DVSDT_NORMPACKED3: count = 3; break;
	default: count = 4; break;
	}
	if (component >= count)
		return literal(component == 3 ? 1.0f : 0.0f);
	switch (type)
	{
	case D3DVSDT_D3DCOLOR: case D3DVSDT_PBYTE1: case D3DVSDT_PBYTE2: case D3DVSDT_PBYTE3: case D3DVSDT_PBYTE4:
		return leaf(_op_input, element * 4 + component, 0.0f, 1.0f);
	case D3DVSDT_NORMSHORT1: case D3DVSDT_NORMSHORT2: case D3DVSDT_NORMSHORT3: case D3DVSDT_NORMSHORT4:
		value = leaf(_op_input, element * 4 + component, -32768.0f, 32767.0f);
		return maximum(multiply(value, literal(1.0f / 32767.0f)), literal(-1.0f));
	default:
		return leaf(_op_input, element * 4 + component, -UNBOUNDED, UNBOUNDED);
	}
}

enum
{
	_mac_nop, _mac_mov, _mac_mul, _mac_add, _mac_mad, _mac_dp3, _mac_dph, _mac_dp4,
	_mac_dst, _mac_min, _mac_max, _mac_slt, _mac_sge, _mac_arl,
	_ilu_nop = 0, _ilu_mov, _ilu_rcp, _ilu_rcc, _ilu_rsq, _ilu_exp, _ilu_log, _ilu_lit,
	_mux_temporary = 1, _mux_input, _mux_constant,
	_output_position = 0, _output_diffuse = 3, _output_specular = 4, _output_fog = 5, _output_texture0 = 9,
	_output_count = 13,
	POSITION_REGISTER = 12,
};

struct program_result
{
	int position[4];
	int outputs[_output_count][4];
};

static int reciprocal_root(int value)
{
	int x = absolute(value), half = multiply(x, literal(0.5f)), y, step;

	if (graph.nodes[x].op == _op_literal)
		return literal(1.0f / sqrtf(graph.nodes[x].literal));
	y = node_new(_op_reciprocal_root, x, -1, -1, 0, 0.0f, 0.0f, UNBOUNDED);
	for (step = 0; step < 2; step++)
		y = multiply(y, subtract(literal(1.5f), multiply(half, multiply(y, y))));
	return y;
}

/* the constants a program reads by name, a bit for each component, and those
of them that are zero at a draw */
struct constant_bits
{
	unsigned long bits[RETRO_CONSTANT_COUNT / 8];
};

static struct constant_bits zero_constants;

static BOOL constant_bit(const struct constant_bits *constants, int index)
{
	return (constants->bits[index >> 5] >> (index & 31)) & 1;
}

static void constants_read(const struct retro_vertex_program *program, struct constant_bits *constants)
{
	unsigned long index;
	int component;

	memset(constants, 0, sizeof(*constants));
	for (index = 0; index < program->instruction_count; index++)
	{
		const struct retro_vertex_instruction *instruction = &program->instructions[index];
		const struct retro_vertex_operand *operands[3];
		int which;

		operands[0] = &instruction->a;
		operands[1] = &instruction->b;
		operands[2] = &instruction->c;
		if (instruction->relative || instruction->constant >= RETRO_CONSTANT_COUNT)
			continue;
		for (which = 0; which < 3; which++)
		{
			if (!(instruction->reads & (1 << which)) || operands[which]->mux != _mux_constant)
				continue;
			for (component = 0; component < 4; component++)
			{
				int bit = instruction->constant * 4 + operands[which]->swizzle[component];

				constants->bits[bit >> 5] |= 1UL << (bit & 31);
			}
		}
	}
}

static int constant(int index)
{
	return constant_bit(&zero_constants, index) ? literal(0.0f) : leaf(_op_constant, index, -UNBOUNDED, UNBOUNDED);
}

static int attribute(const struct pipeline_key *key, int index)
{
	unsigned long bit = 1UL << (index & 31);

	return key->attribute_zeros[index >> 5] & bit ? literal(0.0f) : key->attribute_ones[index >> 5] & bit ?
		literal(1.0f) : leaf(_op_attribute, index, -UNBOUNDED, UNBOUNDED);
}

static void program_build(const struct retro_vertex_program *program, const struct pipeline_key *key,
	struct program_result *result)
{
	unsigned long elements = key->elements;
	int registers[13][4], inputs[RETRO_ATTRIBUTE_COUNT][4], clip[4];
	int zero = literal(0.0f), one = literal(1.0f);
	int address = zero, index, component;
	BOOL captured = FALSE;

	for (index = 0; index < 13; index++)
		for (component = 0; component < 4; component++)
			registers[index][component] = zero;
	registers[POSITION_REGISTER][3] = one;
	for (index = 0; index < _output_count; index++)
		for (component = 0; component < 4; component++)
			result->outputs[index][component] = component == 3 || index == _output_fog ? one : zero;
	for (index = 0; index < RETRO_ATTRIBUTE_COUNT; index++)
		for (component = 0; component < 4; component++)
			inputs[index][component] = attribute(key, index * 4 + component);
	for (index = 0; index < (int)program->element_count; index++)
		if (elements & (1UL << index))
			for (component = 0; component < 4; component++)
				inputs[program->elements[index].reg][component] = element_component(program, index, component);

	for (index = 0; index < (int)program->instruction_count; index++)
	{
		const struct retro_vertex_instruction *instruction = &program->instructions[index];
		const struct retro_vertex_operand *operands[3];
		int values[3][4], mac[4], ilu[4], which, dot;

		operands[0] = &instruction->a;
		operands[1] = &instruction->b;
		operands[2] = &instruction->c;
		for (which = 0; which < 3; which++)
		{
			const struct retro_vertex_operand *operand = operands[which];

			for (component = 0; component < 4; component++)
			{
				int from = operand->swizzle[component], value = zero;

				if (!(instruction->reads & (1 << which)))
					;
				else if (operand->mux == _mux_temporary)
					value = registers[operand->index < 13 ? operand->index : 0][from];
				else if (operand->mux == _mux_input)
					value = inputs[instruction->input][from];
				else if (operand->mux == _mux_constant)
				{
					int number = instruction->constant < RETRO_CONSTANT_COUNT ? instruction->constant :
						RETRO_CONSTANT_COUNT - 1;

					value = instruction->relative ? node_new(_op_relative, address, -1, -1, number * 4 + from, 0.0f,
						-UNBOUNDED, UNBOUNDED) : constant(number * 4 + from);
				}
				values[which][component] = operand->negate ? negate(value) : value;
			}
		}
#define A values[0]
#define B values[1]
#define C values[2]
		for (component = 0; component < 4; component++)
			mac[component] = ilu[component] = zero;
		switch (instruction->mac)
		{
		case _mac_mov: case _mac_arl:
			memcpy(mac, A, sizeof(mac));
			break;
		case _mac_mul:
			for (component = 0; component < 4; component++)
				mac[component] = multiply(A[component], B[component]);
			break;
		case _mac_add:
			for (component = 0; component < 4; component++)
				mac[component] = add(A[component], C[component]);
			break;
		case _mac_mad:
			for (component = 0; component < 4; component++)
				mac[component] = add(multiply(A[component], B[component]), C[component]);
			break;
		case _mac_dp3: case _mac_dph: case _mac_dp4:
			dot = add(add(multiply(A[0], B[0]), multiply(A[1], B[1])), multiply(A[2], B[2]));
			if (instruction->mac == _mac_dph)
				dot = add(dot, B[3]);
			else if (instruction->mac == _mac_dp4)
				dot = add(dot, multiply(A[3], B[3]));
			mac[0] = mac[1] = mac[2] = mac[3] = dot;
			break;
		case _mac_dst:
			mac[0] = one;
			mac[1] = multiply(A[1], B[1]);
			mac[2] = A[2];
			mac[3] = B[3];
			break;
		case _mac_min:
			for (component = 0; component < 4; component++)
				mac[component] = minimum(A[component], B[component]);
			break;
		case _mac_max:
			for (component = 0; component < 4; component++)
				mac[component] = maximum(A[component], B[component]);
			break;
		case _mac_slt: case _mac_sge:
			for (component = 0; component < 4; component++)
			{
				int difference = subtract(A[component], B[component]);

				mac[component] = instruction->mac == _mac_sge ? choose(difference, one, zero) : choose(difference, zero, one);
			}
			break;
		default:
			break;
		}
		switch (instruction->ilu)
		{
		case _ilu_mov:
			memcpy(ilu, C, sizeof(ilu));
			break;
		case _ilu_rcp: case _ilu_rcc:
			ilu[0] = ilu[1] = ilu[2] = ilu[3] = divide(one, C[0]);
			break;
		case _ilu_rsq:
			ilu[0] = ilu[1] = ilu[2] = ilu[3] = reciprocal_root(C[0]);
			break;
		case _ilu_exp:
			ilu[0] = function(_op_exponent, function(_op_floor, C[0], -1), -1);
			ilu[1] = subtract(C[0], function(_op_floor, C[0], -1));
			ilu[2] = function(_op_exponent, C[0], -1);
			ilu[3] = one;
			break;
		case _ilu_log:
			ilu[0] = function(_op_log_exponent, absolute(C[0]), -1);
			ilu[1] = function(_op_log_mantissa, absolute(C[0]), -1);
			ilu[2] = function(_op_logarithm, absolute(C[0]), -1);
			ilu[3] = one;
			break;
		case _ilu_lit:
			ilu[0] = ilu[3] = one;
			ilu[1] = maximum(C[0], zero);
			ilu[2] = choose(negate(C[0]), zero, function(_op_power, maximum(C[1], zero), clamp(C[3], -127.9961f, 127.9961f)));
			break;
		default:
			break;
		}
#undef A
#undef B
#undef C
		if (instruction->captures_clip)
		{
			memcpy(clip, registers[POSITION_REGISTER], sizeof(clip));
			captured = TRUE;
		}
		if (instruction->mac == _mac_arl)
		{
			address = node_new(_op_address, clamp(add(mac[0], literal(0.001f)), 0.0f, (float)(RETRO_CONSTANT_COUNT - 1)),
				-1, -1, 0, 0.0f, 0.0f, UNBOUNDED);
		}
		else if (instruction->mac != _mac_nop && instruction->temporary <= POSITION_REGISTER)
		{
			for (component = 0; component < 4; component++)
				if (instruction->mac_mask & (8 >> component))
					registers[instruction->temporary][component] = mac[component];
		}
		if (instruction->ilu != _ilu_nop && instruction->ilu_temporary <= POSITION_REGISTER)
		{
			for (component = 0; component < 4; component++)
				if (instruction->ilu_mask & (8 >> component))
					registers[instruction->ilu_temporary][component] = ilu[component];
		}
		if (instruction->output_mask && (instruction->output_from_ilu ? instruction->ilu : instruction->mac) != 0)
		{
			const int *source = instruction->output_from_ilu ? ilu : mac;
			int *destination = instruction->output_address == _output_position ? registers[POSITION_REGISTER] :
				result->outputs[instruction->output_address];

			for (component = 0; component < 4; component++)
				if (instruction->output_mask & (8 >> component))
					destination[component] = source[component];
		}
	}

	/* the position in clip space (retro_vertex_run's end) */
	{
		int position[4], w;

		for (component = 0; component < 3; component++)
		{
			/* (the device's own viewport: attributes past the vertex's) */
			int scale = leaf(_op_attribute, (RETRO_ATTRIBUTE_COUNT + 0) * 4 + component, -UNBOUNDED, UNBOUNDED);
			int offset = leaf(_op_attribute, (RETRO_ATTRIBUTE_COUNT + 1) * 4 + component, -UNBOUNDED, UNBOUNDED);
			int constant_scale = leaf(_op_constant, (RETRO_CONSTANT_BIAS - 38) * 4 + component, -UNBOUNDED, UNBOUNDED);
			int constant_offset = leaf(_op_constant, (RETRO_CONSTANT_BIAS - 37) * 4 + component, -UNBOUNDED, UNBOUNDED);

			if (captured)
			{
				position[component] = add(multiply(clip[component], divide(constant_scale, scale)),
					multiply(clip[3], divide(subtract(constant_offset, offset), scale)));
			}
			else
			{
				position[component] = multiply(multiply(subtract(registers[POSITION_REGISTER][component], offset),
					divide(one, scale)), registers[POSITION_REGISTER][3]);
			}
		}
		w = captured ? clip[3] : registers[POSITION_REGISTER][3];
		position[3] = w;
		position[2] = subtract(multiply(position[2], literal(2.0f)), w);
		/* (a w of zero: behind the camera, for the clipper) */
		if (!graph.nodes[w].uniform)
		{
			position[3] = choose(negate(absolute(w)), literal(-1.0f), w);
		}
		memcpy(result->position, position, sizeof(position));
	}
}

/* ---------- the register combiners in it (retro_pixel.c's combiners_run) */

static int combiner_input(int (*registers)[4], unsigned long input, BOOL alpha_portion, int component)
{
	const int *source = registers[input & 0x0f];
	int value = source[(input & 0x10) ? 3 : alpha_portion ? 2 : component];

	switch (input & 0xe0)
	{
	case 0x00: return maximum(value, literal(0.0f));
	case 0x20: return subtract(literal(1.0f), clamp(value, 0.0f, 1.0f));
	case 0x40: return subtract(multiply(maximum(value, literal(0.0f)), literal(2.0f)), literal(1.0f));
	case 0x60: return subtract(literal(1.0f), multiply(maximum(value, literal(0.0f)), literal(2.0f)));
	case 0x80: return subtract(maximum(value, literal(0.0f)), literal(0.5f));
	case 0xa0: return subtract(literal(0.5f), maximum(value, literal(0.0f)));
	case 0xc0: return value;
	default: return negate(value);
	}
}

static int output_mapped(int value, unsigned long flags)
{
	switch (flags & 0x38)
	{
	case 0x08: value = subtract(value, literal(0.5f)); break;
	case 0x10: value = multiply(value, literal(2.0f)); break;
	case 0x18: value = multiply(subtract(value, literal(0.5f)), literal(2.0f)); break;
	case 0x20: value = multiply(value, literal(4.0f)); break;
	case 0x30: value = multiply(value, literal(0.5f)); break;
	default: break;
	}
	return clamp(value, -1.0f, 1.0f);
}

static int final_input(int (*registers)[4], unsigned long input, BOOL alpha_portion, int component)
{
	const int *source = registers[input & 0x0f];
	int value = clamp(source[(input & 0x10) ? 3 : alpha_portion ? 2 : component], 0.0f, 1.0f);

	return (input & 0x20) ? subtract(literal(1.0f), value) : value;
}

static void shader_constant(int which, int *out)
{
	int component;

	for (component = 0; component < 4; component++)
		out[component] = leaf(_op_shader_constant, which * 4 + component, 0.0f, 1.0f);
}

static void combiners_build(const int *diffuse, const int *specular, int fog, unsigned long textures, int *result)
{
	enum { _zero, _c0, _c1, _fog, _v0, _v1, _t0 = 8, _r0 = 12, _r1, _sum, _product };
	int registers[16][4];
	const DWORD *state = D3D__RenderState;
	unsigned long count = state[D3DRS_PSCOMBINERCOUNT] & 0xff;
	BOOL unique_c0 = (state[D3DRS_PSCOMBINERCOUNT] & 0x1000) != 0;
	BOOL unique_c1 = (state[D3DRS_PSCOMBINERCOUNT] & 0x10000) != 0;
	BOOL mux_msb = (state[D3DRS_PSCOMBINERCOUNT] & 0x100) != 0;
	DWORD final_abcd = state[D3DRS_PSFINALCOMBINERINPUTSABCD], final_efg = state[D3DRS_PSFINALCOMBINERINPUTSEFG];
	int index, component, zero = literal(0.0f);
	unsigned long stage;

	for (index = 0; index < 16; index++)
		for (component = 0; component < 4; component++)
			registers[index][component] = zero;
	shader_constant(_shader_constant_fog, registers[_fog]);
	registers[_fog][3] = clamp(fog, 0.0f, 1.0f);
	memcpy(registers[_v0], diffuse, sizeof(registers[0]));
	memcpy(registers[_v1], specular, sizeof(registers[0]));
	if (RETRO_HOT_CORE(final_abcd, final_efg))
		registers[_v1][3] = zero;
	for (index = 0; index < 4; index++)
		for (component = 0; component < 4; component++)
			registers[_t0 + index][component] = textures >> (16 + index * 4 + component) & 1 ?
				leaf(_op_shader_constant, (_shader_constant_texture0 + index) * 4 + component, 0.0f, 1.0f) :
				literal(textures >> (index * 4 + component) & 1 ? 1.0f : 0.0f);
	registers[_r0][3] = registers[_t0][3];
	if (count > 8)
		count = 8;
	for (stage = 0; stage < count; stage++)
	{
		int products[2][3][3];
		int portion;

		shader_constant(_shader_constant_c0 + (unique_c0 ? (int)stage : 0), registers[_c0]);
		shader_constant(_shader_constant_c1 + (unique_c1 ? (int)stage : 0), registers[_c1]);
		for (portion = 0; portion < 2; portion++)
		{
			DWORD inputs = portion ? state[D3DRS_PSALPHAINPUTS0 + stage] : state[D3DRS_PSRGBINPUTS0 + stage];
			DWORD outputs = portion ? state[D3DRS_PSALPHAOUTPUTS0 + stage] : state[D3DRS_PSRGBOUTPUTS0 + stage];
			unsigned long flags = outputs >> 12;
			int ab[3], cd[3];

			for (component = 0; component < (portion ? 1 : 3); component++)
			{
				ab[component] = multiply(combiner_input(registers, (inputs >> 24) & 0xff, portion, component),
					combiner_input(registers, (inputs >> 16) & 0xff, portion, component));
				cd[component] = multiply(combiner_input(registers, (inputs >> 8) & 0xff, portion, component),
					combiner_input(registers, inputs & 0xff, portion, component));
			}
			if (!portion && (flags & 0x02))
				ab[0] = ab[1] = ab[2] = add(add(ab[0], ab[1]), ab[2]);
			if (!portion && (flags & 0x01))
				cd[0] = cd[1] = cd[2] = add(add(cd[0], cd[1]), cd[2]);
			for (component = 0; component < (portion ? 1 : 3); component++)
			{
				int sum;

				/* (the low bit's form, which no vertex's color can follow, is
				taken for the high bit's) */
				if (flags & 0x04)
					sum = choose(subtract(registers[_r0][3], literal(0.5f)), cd[component], ab[component]);
				else
					sum = add(ab[component], cd[component]);
				(void)mux_msb;
				products[portion][0][component] = output_mapped(ab[component], flags);
				products[portion][1][component] = output_mapped(cd[component], flags);
				products[portion][2][component] = output_mapped(sum, flags);
			}
		}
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

				if (reg != _v0 && reg != _v1 && (reg < _t0 || reg > _r1))
					continue;
				if (portion)
				{
					registers[reg][3] = products[1][which][0];
					continue;
				}
				for (component = 0; component < 3; component++)
					registers[reg][component] = products[0][which][component];
				if ((which == 0 && (flags & 0x80)) || (which == 1 && (flags & 0x40)))
					registers[reg][3] = products[0][which][2];
			}
		}
	}
	if (final_abcd == 0 && final_efg == 0)
	{
		for (component = 0; component < 4; component++)
			result[component] = clamp(registers[_r0][component], 0.0f, 1.0f);
		return;
	}
	shader_constant(_shader_constant_final0, registers[_c0]);
	shader_constant(_shader_constant_final1, registers[_c1]);
	for (component = 0; component < 3; component++)
	{
		unsigned long settings = final_efg & 0xff;
		int v1 = clamp(registers[_v1][component], 0.0f, 1.0f), r0 = clamp(registers[_r0][component], 0.0f, 1.0f);
		int sum = add((settings & 0x40) ? subtract(literal(1.0f), v1) : v1,
			(settings & 0x20) ? subtract(literal(1.0f), r0) : r0);

		registers[_product][component] = multiply(final_input(registers, (final_efg >> 24) & 0xff, FALSE, component),
			final_input(registers, (final_efg >> 16) & 0xff, FALSE, component));
		registers[_sum][component] = (settings & 0x80) ? clamp(sum, 0.0f, 1.0f) : sum;
	}
	registers[_product][3] = registers[_sum][3] = zero;
	for (component = 0; component < 3; component++)
	{
		int a = final_input(registers, (final_abcd >> 24) & 0xff, FALSE, component);
		int b = final_input(registers, (final_abcd >> 16) & 0xff, FALSE, component);
		int c = final_input(registers, (final_abcd >> 8) & 0xff, FALSE, component);
		int d = final_input(registers, final_abcd & 0xff, FALSE, component);

		/* (a * b + (1 - a) * c, one of the products a difference) */
		result[component] = clamp(add(b == c ? b : add(multiply(a, b), multiply(subtract(literal(1.0f), a), c)), d),
			0.0f, 1.0f);
	}
	result[3] = clamp(final_input(registers, (final_efg >> 8) & 0xff, TRUE, 0), 0.0f, 1.0f);
}

/* ---------- from the graph to the operations */

static struct
{
	short uses[MAXIMUM_NODES];
	short place[MAXIMUM_NODES];
	unsigned char wanted[MAXIMUM_NODES];
} work;

static int operand_count(int op)
{
	switch (op)
	{
	case _op_literal: case _op_constant: case _op_shader_constant: case _op_attribute: case _op_input:
		return 0;
	case _op_negate: case _op_absolute: case _op_reciprocal_root: case _op_address: case _op_relative:
	case _op_floor: case _op_exponent: case _op_logarithm: case _op_log_exponent: case _op_log_mantissa:
		return 1;
	case _op_multiply_add: case _op_multiply_subtract: case _op_subtract_multiply: case _op_select:
		return 3;
	default:
		return 2;
	}
}

static void want(const struct output *outputs, int count)
{
	int index;

	memset(work.uses, 0, sizeof(work.uses));
	memset(work.wanted, 0, sizeof(work.wanted));
	for (index = 0; index < count; index++)
	{
		work.wanted[outputs[index].node] = TRUE;
		work.uses[outputs[index].node]++;
	}
	/* (a node's operands are before it) */
	for (index = graph.count - 1; index >= 0; index--)
	{
		const struct node *node = &graph.nodes[index];
		int operands = work.wanted[index] ? operand_count(node->op) : 0;

		if (operands > 0)
			work.wanted[node->a] = TRUE, work.uses[node->a]++;
		if (operands > 1)
			work.wanted[node->b] = TRUE, work.uses[node->b]++;
		if (operands > 2)
			work.wanted[node->c] = TRUE, work.uses[node->c]++;
	}
}

/* a product used once, by a sum, in one with it */
static void fuse(void)
{
	int index;

	for (index = 0; index < graph.count; index++)
	{
		struct node *node = &graph.nodes[index];
		const struct node *a, *b;

		if (!work.wanted[index] || node->uniform || (node->op != _op_add && node->op != _op_subtract))
			continue;
		a = &graph.nodes[node->a];
		b = &graph.nodes[node->b];
		if (a->op == _op_multiply && !a->uniform && work.uses[node->a] == 1)
		{
			node->op = node->op == _op_add ? _op_multiply_add : _op_multiply_subtract;
			node->c = node->b;
			node->b = a->b;
			node->a = a->a;
		}
		else if (b->op == _op_multiply && !b->uniform && work.uses[node->b] == 1)
		{
			node->op = node->op == _op_add ? _op_multiply_add : _op_subtract_multiply;
			node->c = node->a;
			node->a = b->a;
			node->b = b->b;
		}
	}
}

static void operation_from(struct operation *operation, const struct retro_vertex_program *program, int index, int place)
{
	const struct node *node = &graph.nodes[index];
	int operands = operand_count(node->op);

	operation->op = node->op;
	operation->type = node->op == _op_input ? program->elements[node->index / 4].type : 0;
	operation->result = (short)place;
	operation->a = operands > 0 ? work.place[node->a] : -1;
	operation->b = operands > 1 ? work.place[node->b] : -1;
	operation->c = operands > 2 ? work.place[node->c] : -1;
	operation->index = node->index;
	operation->literal = node->literal;
}

static void output_add(struct pipeline *pipeline, int node, unsigned long offset, int byte)
{
	struct output *output = &pipeline->outputs[pipeline->output_count++];

	output->node = (short)node;
	output->offset = (unsigned short)offset;
	output->byte = (unsigned char)byte;
}

static void code_make(struct pipeline *pipeline, const struct retro_vertex_program *program,
	const unsigned long *strides);

static struct pipeline *pipeline_build(const struct pipeline_key *key, const unsigned long *strides)
{
	const struct retro_vertex_program *program = key->program;
	struct pipeline *pipeline = calloc(1, sizeof(*pipeline));
	struct program_result vertex;
	int color[4], diffuse[4], specular[4];
	int index, component, stage, uniforms = 0, operations = 0, place;

	if (!pipeline)
		return NULL;
	pipeline->key = *key;
	graph.count = 0;
	graph.full = FALSE;
	memset(graph.hash, 0xff, sizeof(graph.hash));
	program_build(program, key, &vertex);
	for (component = 0; component < 4; component++)
	{
		diffuse[component] = clamp(vertex.outputs[_output_diffuse][component], 0.0f, 1.0f);
		specular[component] = clamp(vertex.outputs[_output_specular][component], 0.0f, 1.0f);
	}
	/* (only what judges what the units do: retro_pipeline_judge) */
	if (key->stages == STAGES_JUDGE)
	{
		for (component = 0; component < 4; component++)
			output_add(pipeline, diffuse[component], offsetof(struct retro_vertex, texture) + component * 4, FALSE);
		for (component = 0; component < 4; component++)
			output_add(pipeline, specular[component], offsetof(struct retro_vertex, texture) + 16 + component * 4, FALSE);
		output_add(pipeline, vertex.outputs[_output_fog][0], offsetof(struct retro_vertex, texture) + 32, FALSE);
		goto outputs_known;
	}
	combiners_build(diffuse, specular, vertex.outputs[_output_fog][0], key->textures, color);

	for (component = 0; component < 4; component++)
		output_add(pipeline, vertex.position[component], offsetof(struct retro_vertex, position) + component * 4, FALSE);
	for (stage = 0; stage < 4; stage++)
	{
		const int *coordinates = vertex.outputs[_output_texture0 + stage];
		int count = is_literal(coordinates[2], 0.0f) && is_literal(coordinates[3], 1.0f) ? 2 : 4;

		pipeline->result.texture_size[stage] = count;
		for (component = 0; component < count && (key->stages & (1UL << stage)); component++)
			output_add(pipeline, coordinates[component],
				offsetof(struct retro_vertex, texture) + stage * 16 + component * 4, FALSE);
	}
	pipeline->result.color_uniform = graph.nodes[color[0]].uniform && graph.nodes[color[1]].uniform &&
		graph.nodes[color[2]].uniform && graph.nodes[color[3]].uniform;
	for (component = 0; component < 4; component++)
	{
		int byte = add(multiply(color[component], literal(255.0f)), literal(0.5f));

		output_add(pipeline, byte, offsetof(struct retro_vertex, diffuse) + component, TRUE);
	}
outputs_known:
	if (graph.full)
	{
		pipeline->failed = TRUE;
		return pipeline;
	}

	want(pipeline->outputs, pipeline->output_count);
	fuse();
	want(pipeline->outputs, pipeline->output_count);
	for (index = 0; index < graph.count; index++)
	{
		if (!work.wanted[index])
			continue;
		if (graph.nodes[index].uniform)
			uniforms++;
		else
			operations++;
	}
	pipeline->uniform_operations = malloc((uniforms + 1) * sizeof(*pipeline->uniform_operations));
	pipeline->operations = malloc((operations + 1) * sizeof(*pipeline->operations));
	if (!pipeline->uniform_operations || !pipeline->operations)
	{
		pipeline->failed = TRUE;
		return pipeline;
	}
	for (index = 0, place = uniforms; index < graph.count; index++)
	{
		if (!work.wanted[index])
			continue;
		if (graph.nodes[index].uniform)
		{
			work.place[index] = pipeline->uniform_count;
			operation_from(&pipeline->uniform_operations[pipeline->uniform_count], program, index, pipeline->uniform_count);
			pipeline->uniform_count++;
		}
		else
		{
			work.place[index] = (short)place;
			operation_from(&pipeline->operations[pipeline->operation_count++], program, index, place++);
		}
	}
	pipeline->place_count = (short)place;
	for (index = 0; index < pipeline->output_count; index++)
		pipeline->outputs[index].node = work.place[pipeline->outputs[index].node];
	for (component = 0; component < 4; component++)
		pipeline->color[component] = pipeline->outputs[pipeline->output_count - 4 + component].node;
	/* (a color of the draw's is not written for each vertex) */
	if (pipeline->result.color_uniform)
		pipeline->output_count -= 4;
	code_make(pipeline, program, strides);
	return pipeline;
}

/* room for more: those go that have not run for a while (some hundred
frames; another level's, mostly), or all if that is few of them */
static void pipelines_clear(void)
{
	unsigned long age = 30000, before = pipeline_count;
	int index;

	for (;;)
	{
		for (index = 0; index < PIPELINE_BUCKETS; index++)
		{
			struct pipeline **link = &buckets[index], *pipeline;

			while ((pipeline = *link) != NULL)
			{
				if (age && pipeline_runs - pipeline->used < age)
				{
					link = &pipeline->next;
					continue;
				}
				*link = pipeline->next;
				free(pipeline->uniform_operations);
				free(pipeline->operations);
				free(pipeline);
				pipeline_count--;
			}
		}
		if (!age || pipeline_count <= MAXIMUM_PIPELINES * 3 / 4)
			break;
		age = 0;
	}
	platform_log("vertex pipelines: %lu of %lu kept", pipeline_count, before);
}

/* ---------- running it */

static float shader_constants[SHADER_CONSTANT_COUNT * 4];
static float byte_values[256], packed_values[2048], packed_z_values[1024];

static void tables_make(void)
{
	int index;

	if (packed_values[1] != 0.0f)
		return;
	for (index = 0; index < 256; index++)
		byte_values[index] = index * (1.0f / 255.0f);
	for (index = 0; index < 2048; index++)
		packed_values[index] = (index < 1024 ? index : index - 2048) / 1023.0f;
	for (index = 0; index < 1024; index++)
		packed_z_values[index] = (index < 512 ? index : index - 1024) / 511.0f;
}

/* (mostly the last draw's) */
static void shader_constant_read(int index, DWORD color)
{
	static DWORD last[SHADER_CONSTANT_COUNT];

	if (last[index] == color)
		return;
	last[index] = color;
	retro_color_to_floats(color, shader_constants + index * 4);
}

static void shader_constants_read(void)
{
	const DWORD *state = D3D__RenderState;
	int stage;

	for (stage = 0; stage < 8; stage++)
	{
		shader_constant_read(_shader_constant_c0 + stage, state[D3DRS_PSCONSTANT0_0 + stage]);
		shader_constant_read(_shader_constant_c1 + stage, state[D3DRS_PSCONSTANT1_0 + stage]);
	}
	shader_constant_read(_shader_constant_final0, state[D3DRS_PSFINALCOMBINERCONSTANT0]);
	shader_constant_read(_shader_constant_final1, state[D3DRS_PSFINALCOMBINERCONSTANT1]);
	shader_constant_read(_shader_constant_fog, state[D3DRS_FOGCOLOR]);
	memcpy(shader_constants + _shader_constant_texture0 * 4, retro_pixel_texture_values(), 16 * sizeof(float));
}

static float input_value(int type, const unsigned char *source, int component)
{
	DWORD packed;

	switch (type)
	{
	case D3DVSDT_D3DCOLOR:
		memcpy(&packed, source, 4);
		return byte_values[packed >> (component == 3 ? 24 : 16 - component * 8) & 0xff];
	case D3DVSDT_PBYTE1: case D3DVSDT_PBYTE2: case D3DVSDT_PBYTE3: case D3DVSDT_PBYTE4:
		return byte_values[source[component]];
	case D3DVSDT_SHORT1: case D3DVSDT_SHORT2: case D3DVSDT_SHORT3: case D3DVSDT_SHORT4:
	case D3DVSDT_NORMSHORT1: case D3DVSDT_NORMSHORT2: case D3DVSDT_NORMSHORT3: case D3DVSDT_NORMSHORT4:
		return ((const short *)source)[component];
	case D3DVSDT_NORMPACKED3:
		memcpy(&packed, source, 4);
		return component == 0 ? packed_values[packed & 0x7ff] : component == 1 ? packed_values[packed >> 11 & 0x7ff] :
			packed_z_values[packed >> 22];
	default:
		return ((const float *)source)[component];
	}
}

static float evaluate(int op, float a, float b, float c)
{
	switch (op)
	{
	case _op_add: return a + b;
	case _op_subtract: return a - b;
	case _op_multiply: return a * b;
	case _op_divide: return a / b;
	case _op_multiply_add: return a * b + c;
	case _op_multiply_subtract: return a * b - c;
	case _op_subtract_multiply: return c - a * b;
	case _op_negate: return -a;
	case _op_absolute: return fabsf(a);
	case _op_minimum: return a < b ? a : b;
	case _op_maximum: return a > b ? a : b;
	case _op_select: return a >= 0.0f ? b : c;
	case _op_reciprocal_root: return 1.0f / sqrtf(a);
	case _op_floor: case _op_address: return floorf(a);
	case _op_exponent: return (float)pow(2.0, a);
	case _op_logarithm: return a == 0.0f ? -1.0e30f : (float)(log(a) / log(2.0));
	case _op_power: return (float)pow(a, b);
	case _op_log_exponent: case _op_log_mantissa:
	{
		int exponent;
		double mantissa;

		if (a == 0.0f)
			return op == _op_log_exponent ? -1.0e30f : 1.0f;
		mantissa = frexp(a, &exponent);
		return op == _op_log_exponent ? (float)(exponent - 1) : (float)(mantissa * 2.0);
	}
	default: return 0.0f;
	}
}

static float relative_constant(const float *constants, float address, int index)
{
	int at = (int)address * 4 + index;

	return at >= 0 && at < RETRO_CONSTANT_COUNT * 4 ? constants[at] : 0.0f;
}

static void uniforms_run(const struct pipeline *pipeline, const float *constants, const float *attributes, float *places)
{
	int index;

	for (index = 0; index < pipeline->uniform_count; index++)
	{
		const struct operation *operation = &pipeline->uniform_operations[index];

		switch (operation->op)
		{
		case _op_literal: places[index] = operation->literal; break;
		case _op_constant: places[index] = constants[operation->index]; break;
		case _op_shader_constant: places[index] = shader_constants[operation->index]; break;
		case _op_attribute: places[index] = attributes[operation->index]; break;
		case _op_relative:
			places[index] = relative_constant(constants, places[operation->a], operation->index);
			break;
		case _op_multiply: places[index] = places[operation->a] * places[operation->b]; break;
		case _op_add: places[index] = places[operation->a] + places[operation->b]; break;
		default:
			places[index] = evaluate(operation->op, places[operation->a], operation->b >= 0 ? places[operation->b] : 0.0f,
				operation->c >= 0 ? places[operation->c] : 0.0f);
			break;
		}
	}
}

/* the operations over a batch of vertices, one after another */
static void batches_run(const struct pipeline *pipeline, const struct retro_pipeline_draw *draw, const float *constants,
	const float *uniforms, unsigned long count, struct retro_vertex *out)
{
	static float (*places)[BATCH];
	static int capacity;
	int varying = pipeline->place_count - pipeline->uniform_count;
	unsigned long first;

	if (varying > capacity)
	{
		free(places);
		places = malloc(varying * sizeof(*places));
		capacity = places ? varying : 0;
		if (!places)
			return;
	}
	for (first = 0; first < count; first += BATCH)
	{
		int batch = count - first < BATCH ? (int)(count - first) : BATCH;
		int index, vertex;

		for (index = 0; index < pipeline->operation_count; index++)
		{
			const struct operation *operation = &pipeline->operations[index];
			float *result = places[operation->result - pipeline->uniform_count];
			const float *operands[3];
			int steps[3], which;
			short from[3];

			if (operation->op == _op_input)
			{
				int element = operation->index / 4;
				const struct retro_vertex_element *declared = &pipeline->key.program->elements[element];
				unsigned long stride = draw->strides[element];
				const unsigned char *source = draw->bases[element] + first * stride;

				(void)declared;
				if (draw->list)
				{
					for (vertex = 0; vertex < batch; vertex++)
						result[vertex] = input_value(operation->type, draw->bases[element] + draw->list[first + vertex] * stride,
							operation->index % 4);
					continue;
				}
				for (vertex = 0; vertex < batch; vertex++, source += stride)
					result[vertex] = input_value(operation->type, source, operation->index % 4);
				continue;
			}
			from[0] = operation->a;
			from[1] = operation->b;
			from[2] = operation->c;
			for (which = 0; which < 3; which++)
			{
				if (from[which] < pipeline->uniform_count)
				{
					operands[which] = uniforms + (from[which] >= 0 ? from[which] : 0);
					steps[which] = 0;
				}
				else
				{
					operands[which] = places[from[which] - pipeline->uniform_count];
					steps[which] = 1;
				}
			}
#define EACH(expression) \
	for (vertex = 0; vertex < batch; vertex++) \
	{ \
		float a = operands[0][vertex * steps[0]], b = operands[1][vertex * steps[1]], c = operands[2][vertex * steps[2]]; \
		(void)b; \
		(void)c; \
		result[vertex] = expression; \
	}
			switch (operation->op)
			{
			case _op_add: EACH(a + b) break;
			case _op_subtract: EACH(a - b) break;
			case _op_multiply: EACH(a * b) break;
			case _op_multiply_add: EACH(a * b + c) break;
			case _op_multiply_subtract: EACH(a * b - c) break;
			case _op_subtract_multiply: EACH(c - a * b) break;
			case _op_negate: EACH(-a) break;
			case _op_minimum: EACH(a < b ? a : b) break;
			case _op_maximum: EACH(a > b ? a : b) break;
			case _op_select: EACH(a >= 0.0f ? b : c) break;
			case _op_relative: EACH(relative_constant(constants, a, operation->index)) break;
			default: EACH(evaluate(operation->op, a, b, c)) break;
			}
#undef EACH
		}
		for (index = 0; index < pipeline->output_count; index++)
		{
			const struct output *output = &pipeline->outputs[index];
			BOOL uniform = output->node < pipeline->uniform_count;
			const float *source = uniform ? uniforms + output->node : places[output->node - pipeline->uniform_count];
			unsigned char *destination = (unsigned char *)(out + first) + output->offset;

			for (vertex = 0; vertex < batch; vertex++, destination += sizeof(*out))
			{
				float value = source[uniform ? 0 : vertex];

				if (output->byte)
					*destination = (unsigned char)value;
				else
					*(float *)destination = value;
			}
		}
	}
}

/* ---------- PowerPC code */

struct code_arguments
{
	const float *uniforms;
	struct retro_vertex *out;
	const float *constants;
	unsigned long count;
	const float *bytes;
	const float *packed;
	const float *packed_z;
	const unsigned char *streams[4];
	const unsigned short *list;
};

#ifdef PIPELINE_POWERPC

#ifdef __linux__
#include <sys/mman.h>
#endif

enum
{
	CODE_SIZE = 0x180000,
	MAXIMUM_STREAMS = 4,
	/* registers */
	_r_uniforms = 4, _r_out = 5, _r_constants = 6, _r_bytes = 7, _r_packed = 8, _r_packed_z = 9, _r_scratch = 10,
	_r_stream0 = 14, _r_base0 = 18, _r_list = 22, _r_index = 23, _r_address0 = 24, ADDRESS_REGISTERS = 8,
	/* f0 is for the moment, f1 to f13 values, f14 on the uniforms used most */
	_f_first = 1, _f_last = 13, _f_pinned = 14, PINNED = 18,
	/* the frame */
	FRAME_SAVED_GENERAL = 32, FRAME_SAVED_FLOAT = 112, FRAME_SCRATCH = 256, FRAME_MAGIC = 312, FRAME_SPILL = 320,
	SPILLS = 160, FRAME_SIZE = 960,
};

static struct
{
	unsigned int *memory;
	unsigned long used, limit;
	unsigned long generation;
	BOOL failed;
} code;

static void emit(unsigned long instruction)
{
	if (code.used >= code.limit)
	{
		code.failed = TRUE;
		return;
	}
	code.memory[code.used++] = (unsigned int)instruction;
}

/* the forms used */
#define D_FORM(op, rt, ra, d) emit((unsigned long)(op) << 26 | (unsigned long)(rt) << 21 | (unsigned long)(ra) << 16 | ((unsigned long)(d) & 0xffff))
#define X_FORM(op, rt, ra, rb, xo) emit((unsigned long)(op) << 26 | (unsigned long)(rt) << 21 | (unsigned long)(ra) << 16 | (unsigned long)(rb) << 11 | (unsigned long)(xo) << 1)
#define A_FORM(op, rt, ra, rb, rc, xo) emit((unsigned long)(op) << 26 | (unsigned long)(rt) << 21 | (unsigned long)(ra) << 16 | (unsigned long)(rb) << 11 | (unsigned long)(rc) << 6 | (unsigned long)(xo) << 1)
#define LFS(f, d, r) D_FORM(48, f, r, d)
#define LFD(f, d, r) D_FORM(50, f, r, d)
#define STFS(f, d, r) D_FORM(52, f, r, d)
#define STFD(f, d, r) D_FORM(54, f, r, d)
#define LWZ(t, d, r) D_FORM(32, t, r, d)
#define STW(t, d, r) D_FORM(36, t, r, d)
#define LBZ(t, d, r) D_FORM(34, t, r, d)
#define STB(t, d, r) D_FORM(38, t, r, d)
#define LHA(t, d, r) D_FORM(42, t, r, d)
#define LHZU(t, d, r) D_FORM(41, t, r, d)
#define MULLI(t, r, d) D_FORM(7, t, r, d)
#define ADDI(t, r, d) D_FORM(14, t, r, d)
#define ADDIS(t, r, d) D_FORM(15, t, r, d)
#define XORIS(t, r, d) D_FORM(27, r, t, d)
#define LFSX(f, ra, rb) X_FORM(31, f, ra, rb, 535)
#define ADD(t, a, b) X_FORM(31, t, a, b, 266)
#define RLWINM(a, s, sh, mb, me) emit(21UL << 26 | (unsigned long)(s) << 21 | (unsigned long)(a) << 16 | (unsigned long)(sh) << 11 | (unsigned long)(mb) << 6 | (unsigned long)(me) << 1)
#define FADDS(t, a, b) A_FORM(59, t, a, b, 0, 21)
#define FSUBS(t, a, b) A_FORM(59, t, a, b, 0, 20)
#define FMULS(t, a, c) A_FORM(59, t, a, 0, c, 25)
#define FDIVS(t, a, b) A_FORM(59, t, a, b, 0, 18)
#define FMADDS(t, a, c, b) A_FORM(59, t, a, b, c, 29)
#define FMSUBS(t, a, c, b) A_FORM(59, t, a, b, c, 28)
#define FNMSUBS(t, a, c, b) A_FORM(59, t, a, b, c, 30)
#define FSEL(t, a, c, b) A_FORM(63, t, a, b, c, 23)
#define FRSQRTE(t, b) A_FORM(63, t, 0, b, 0, 26)
#define FSUB(t, a, b) A_FORM(63, t, a, b, 0, 20)
#define FNEG(t, b) X_FORM(63, t, 0, b, 40)
#define FABS(t, b) X_FORM(63, t, 0, b, 264)
#define FCTIWZ(t, b) X_FORM(63, t, 0, b, 15)

/* which value each register holds while the code is made */
static struct
{
	const struct pipeline *pipeline;
	/* the value in f0 to f31, or -1 */
	short held[32];
	short in[MAXIMUM_NODES];
	short spill[MAXIMUM_NODES];
	short general[MAXIMUM_NODES];
	int spill_count, general_count;
	/* the place of the operation being made, and the uses of each value */
	int at;
	unsigned long locked;
} allocation;

static BOOL operation_uses(const struct operation *operation, int place)
{
	return operation->a == place || operation->b == place || operation->c == place;
}

/* the operation that uses a value next, from one on */
static int next_use(int place, int from)
{
	const struct pipeline *pipeline = allocation.pipeline;
	int index;

	for (index = from; index < pipeline->operation_count; index++)
		if (operation_uses(&pipeline->operations[index], place))
			return index;
	return 0x7fff;
}

static int register_free(void)
{
	int best = -1, farthest = -1, index;

	for (index = _f_first; index <= _f_last; index++)
	{
		int next;

		if (allocation.locked & (1UL << index))
			continue;
		if (allocation.held[index] < 0)
		{
			best = index;
			farthest = 0x7fff;
			break;
		}
		next = next_use(allocation.held[index], allocation.at);
		/* (a uniform need not be saved: rather it) */
		if (next != 0x7fff && allocation.held[index] < allocation.pipeline->uniform_count)
			next += 2;
		if (next > farthest)
		{
			best = index;
			farthest = next;
		}
	}
	if (best < 0)
	{
		code.failed = TRUE;
		return _f_first;
	}
	if (allocation.held[best] >= 0)
	{
		int value = allocation.held[best];

		if (value >= allocation.pipeline->uniform_count && farthest != 0x7fff && allocation.spill[value] < 0)
		{
			if (allocation.spill_count == SPILLS)
				code.failed = TRUE;
			else
				allocation.spill[value] = (short)allocation.spill_count++;
			STFS(best, FRAME_SPILL + allocation.spill[value] * 4, 1);
		}
		allocation.in[value] = -1;
		allocation.held[best] = -1;
	}
	return best;
}

static int register_with(int place)
{
	int reg = allocation.in[place];

	if (reg < 0)
	{
		reg = register_free();
		if (place < allocation.pipeline->uniform_count)
			LFS(reg, place * 4, _r_uniforms);
		else if (allocation.spill[place] >= 0)
			LFS(reg, FRAME_SPILL + allocation.spill[place] * 4, 1);
		else
			code.failed = TRUE;
		allocation.held[reg] = (short)place;
		allocation.in[place] = (short)reg;
	}
	if (reg < 32)
		allocation.locked |= 1UL << reg;
	return reg;
}

/* operands no later operation reads give their registers up */
static void operands_release(const struct operation *operation)
{
	short from[3];
	int which;

	from[0] = operation->a;
	from[1] = operation->b;
	from[2] = operation->c;
	for (which = 0; which < 3; which++)
	{
		int reg;

		if (from[which] < 0 || (reg = allocation.in[from[which]]) < 0 || reg >= _f_pinned)
			continue;
		if (next_use(from[which], allocation.at + 1) == 0x7fff)
		{
			allocation.in[from[which]] = -1;
			allocation.held[reg] = -1;
		}
	}
	allocation.locked = 0;
}

static int register_for_result(int place)
{
	int reg = register_free();

	allocation.held[reg] = (short)place;
	allocation.in[place] = (short)reg;
	return reg;
}

static void code_flush(void *start, unsigned long size)
{
	char *at = (char *)((unsigned long)start & ~31UL), *end = (char *)start + size;
	char *line;

	for (line = at; line < end; line += 32)
		__asm__ volatile("dcbst 0,%0" : : "r"(line));
	__asm__ volatile("sync");
	for (line = at; line < end; line += 32)
		__asm__ volatile("icbi 0,%0" : : "r"(line));
	__asm__ volatile("sync\n\tisync");
}

/* the results a value is, written as soon as it is there */
static void outputs_store(const struct pipeline *pipeline, int place, int reg)
{
	int index;

	for (index = 0; index < pipeline->output_count; index++)
	{
		const struct output *output = &pipeline->outputs[index];

		if (output->node != place)
			continue;
		if (output->byte)
		{
			FCTIWZ(0, reg);
			STFD(0, FRAME_SCRATCH + (index & 3) * 8, 1);
		}
		else
			STFS(reg, output->offset, _r_out);
	}
}

static void operation_emit(const struct pipeline *pipeline, const struct operation *operation,
	const struct retro_vertex_program *program, const signed char *stream_register, const unsigned short *stream_offset)
{
	int a = -1, b = -1, c = -1, result;

	if (operation->op == _op_input)
	{
		int element = operation->index / 4, component = operation->index % 4;
		int base = stream_register[element], offset = stream_offset[element];

		(void)program;
		result = register_for_result(operation->result);
		switch (operation->type)
		{
		case D3DVSDT_D3DCOLOR:
			LBZ(_r_scratch, offset + (component + 1) % 4, base);
			RLWINM(_r_scratch, _r_scratch, 2, 0, 29);
			LFSX(result, _r_bytes, _r_scratch);
			break;
		case D3DVSDT_PBYTE1: case D3DVSDT_PBYTE2: case D3DVSDT_PBYTE3: case D3DVSDT_PBYTE4:
			LBZ(_r_scratch, offset + component, base);
			RLWINM(_r_scratch, _r_scratch, 2, 0, 29);
			LFSX(result, _r_bytes, _r_scratch);
			break;
		case D3DVSDT_SHORT1: case D3DVSDT_SHORT2: case D3DVSDT_SHORT3: case D3DVSDT_SHORT4:
		case D3DVSDT_NORMSHORT1: case D3DVSDT_NORMSHORT2: case D3DVSDT_NORMSHORT3: case D3DVSDT_NORMSHORT4:
			/* (the whole number in the low half of a double of 2^52 and it) */
			LHA(_r_scratch, offset + component * 2, base);
			XORIS(_r_scratch, _r_scratch, 0x8000);
			STW(_r_scratch, FRAME_SCRATCH + 44, 1);
			LFD(result, FRAME_SCRATCH + 40, 1);
			LFD(0, FRAME_MAGIC, 1);
			FSUB(result, result, 0);
			break;
		case D3DVSDT_NORMPACKED3:
			LWZ(_r_scratch, offset, base);
			if (component == 0)
				RLWINM(_r_scratch, _r_scratch, 2, 19, 29);
			else if (component == 1)
				RLWINM(_r_scratch, _r_scratch, 23, 19, 29);
			else
				RLWINM(_r_scratch, _r_scratch, 12, 20, 29);
			LFSX(result, component == 2 ? _r_packed_z : _r_packed, _r_scratch);
			break;
		default:
			LFS(result, offset + component * 4, base);
			break;
		}
		outputs_store(pipeline, operation->result, result);
		return;
	}
	if (operation->op == _op_relative)
	{
		/* (a: the address, whose register has c[a0]'s place) */
		if (operation->a < pipeline->uniform_count || allocation.general[operation->a] < 0)
		{
			code.failed = TRUE;
			return;
		}
		result = register_for_result(operation->result);
		LFS(result, operation->index * 4, allocation.general[operation->a]);
		outputs_store(pipeline, operation->result, result);
		return;
	}
	if (operation->a >= 0)
		a = register_with(operation->a);
	if (operation->b >= 0)
		b = register_with(operation->b);
	if (operation->c >= 0)
		c = register_with(operation->c);
	if (operation->op == _op_address)
	{
		int reg = _r_address0 + allocation.general_count++;

		if (allocation.general_count > ADDRESS_REGISTERS)
		{
			code.failed = TRUE;
			return;
		}
		FCTIWZ(0, a);
		STFD(0, FRAME_SCRATCH + 32, 1);
		LWZ(reg, FRAME_SCRATCH + 36, 1);
		RLWINM(reg, reg, 4, 0, 27);
		ADD(reg, reg, _r_constants);
		allocation.general[operation->result] = (short)reg;
		operands_release(operation);
		return;
	}
	/* (min and max read their operands after f0: any register may be the
	result's, an operand's too) */
	operands_release(operation);
	result = register_for_result(operation->result);
	switch (operation->op)
	{
	case _op_add: FADDS(result, a, b); break;
	case _op_subtract: FSUBS(result, a, b); break;
	case _op_multiply: FMULS(result, a, b); break;
	case _op_divide: FDIVS(result, a, b); break;
	case _op_multiply_add: FMADDS(result, a, b, c); break;
	case _op_multiply_subtract: FMSUBS(result, a, b, c); break;
	case _op_subtract_multiply: FNMSUBS(result, a, b, c); break;
	case _op_negate: FNEG(result, a); break;
	case _op_absolute: FABS(result, a); break;
	case _op_minimum: FSUBS(0, a, b); FSEL(result, 0, b, a); break;
	case _op_maximum: FSUBS(0, a, b); FSEL(result, 0, a, b); break;
	case _op_select: FSEL(result, a, b, c); break;
	case _op_reciprocal_root: FRSQRTE(result, a); break;
	default: code.failed = TRUE; break;
	}
	outputs_store(pipeline, operation->result, result);
}

static void code_make(struct pipeline *pipeline, const struct retro_vertex_program *program, const unsigned long *strides)
{
	static BOOL tried;
	signed char stream_register[RETRO_ATTRIBUTE_COUNT];
	unsigned short stream_offset[RETRO_ATTRIBUTE_COUNT];
	unsigned long stream_strides[MAXIMUM_STREAMS];
	int stream_numbers[MAXIMUM_STREAMS], streams = 0;
	unsigned long start, loop;
	int index, other, pinned;

	if (!code.memory && !tried)
	{
		tried = TRUE;
#ifdef __linux__
		code.memory = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (code.memory == MAP_FAILED)
			code.memory = NULL;
#else
		code.memory = malloc(CODE_SIZE);
#endif
		code.limit = CODE_SIZE / 4;
		if (!code.memory)
			platform_log("vertex pipelines: no memory for their code");
	}
	if (!code.memory)
		return;
	/* (full: everything's code is made again as it is met) */
	if (code.limit - code.used < 0x2000)
	{
		code.used = 0;
		code.generation++;
		platform_log("vertex pipelines: their code is made anew");
	}
	start = code.used;
	code.failed = FALSE;
	pipeline->code = NULL;
	pipeline->code_generation = code.generation;
	for (index = 0; index < (int)program->element_count; index++)
	{
		if (!(pipeline->key.elements & (1UL << index)))
			continue;
		for (other = 0; other < streams; other++)
			if (stream_numbers[other] == program->elements[index].stream)
				break;
		if (other == streams)
		{
			if (streams == MAXIMUM_STREAMS)
				return;
			stream_numbers[streams] = program->elements[index].stream;
			stream_strides[streams++] = strides[index];
		}
		stream_register[index] = (signed char)(_r_stream0 + other);
		stream_offset[index] = program->elements[index].offset;
	}
	allocation.pipeline = pipeline;
	allocation.spill_count = allocation.general_count = 0;
	allocation.locked = 0;
	for (index = 0; index < 32; index++)
		allocation.held[index] = -1;
	for (index = 0; index < pipeline->place_count; index++)
		allocation.in[index] = allocation.spill[index] = allocation.general[index] = -1;

	/* the entry: the registers a function keeps, and the arguments */
	D_FORM(37, 1, 1, -FRAME_SIZE); /* stwu */
	D_FORM(47, 14, 1, FRAME_SAVED_GENERAL); /* stmw */
	for (index = 14; index < 32; index++)
		STFD(index, FRAME_SAVED_FLOAT + (index - 14) * 8, 1);
	LWZ(_r_uniforms, offsetof(struct code_arguments, uniforms), 3);
	LWZ(_r_out, offsetof(struct code_arguments, out), 3);
	LWZ(_r_constants, offsetof(struct code_arguments, constants), 3);
	LWZ(_r_scratch, offsetof(struct code_arguments, count), 3);
	LWZ(_r_bytes, offsetof(struct code_arguments, bytes), 3);
	LWZ(_r_packed, offsetof(struct code_arguments, packed), 3);
	LWZ(_r_packed_z, offsetof(struct code_arguments, packed_z), 3);
	for (index = 0; index < streams; index++)
		LWZ((pipeline->key.listed ? _r_base0 : _r_stream0) + index, offsetof(struct code_arguments, streams) + index * 4, 3);
	if (pipeline->key.listed)
	{
		LWZ(_r_list, offsetof(struct code_arguments, list), 3);
		ADDI(_r_list, _r_list, -2);
	}
	emit(0x7C0903A6UL | (unsigned long)_r_scratch << 21); /* mtctr */
	ADDIS(_r_scratch, 0, 0x4330);
	STW(_r_scratch, FRAME_MAGIC, 1);
	STW(_r_scratch, FRAME_SCRATCH + 40, 1);
	ADDIS(_r_scratch, 0, 0x8000);
	STW(_r_scratch, FRAME_MAGIC + 4, 1);
	/* the uniforms used most stay in registers */
	for (pinned = 0; pinned < PINNED; pinned++)
	{
		int best = -1, most_uses = 0;

		for (index = 0; index < pipeline->uniform_count; index++)
		{
			int uses = 0;

			if (allocation.in[index] >= 0)
				continue;
			for (other = 0; other < pipeline->operation_count; other++)
				uses += operation_uses(&pipeline->operations[other], index);
			for (other = 0; other < pipeline->output_count; other++)
				uses += pipeline->outputs[other].node == index;
			if (uses > most_uses)
			{
				best = index;
				most_uses = uses;
			}
		}
		if (best < 0)
			break;
		allocation.in[best] = (short)(_f_pinned + pinned);
		LFS(_f_pinned + pinned, best * 4, _r_uniforms);
	}

	loop = code.used;
	if (pipeline->key.listed)
	{
		LHZU(_r_index, 2, _r_list);
		for (index = 0; index < streams; index++)
		{
			MULLI(_r_scratch, _r_index, stream_strides[index]);
			ADD(_r_stream0 + index, _r_base0 + index, _r_scratch);
		}
	}
	for (index = 0; index < pipeline->operation_count; index++)
	{
		allocation.at = index;
		operation_emit(pipeline, &pipeline->operations[index], program, stream_register, stream_offset);
	}
	/* results that are the draw's */
	allocation.at = pipeline->operation_count;
	for (index = 0; index < pipeline->output_count; index++)
	{
		int place = pipeline->outputs[index].node, reg;

		if (place >= pipeline->uniform_count)
			continue;
		for (other = 0; other < index; other++)
			if (pipeline->outputs[other].node == place)
				break;
		if (other < index)
			continue;
		reg = register_with(place);
		allocation.locked = 0;
		outputs_store(pipeline, place, reg);
	}
	for (index = 0; index < pipeline->output_count; index++)
	{
		if (!pipeline->outputs[index].byte)
			continue;
		LWZ(_r_scratch, FRAME_SCRATCH + (index & 3) * 8 + 4, 1);
		STB(_r_scratch, pipeline->outputs[index].offset, _r_out);
	}
	ADDI(_r_out, _r_out, sizeof(struct retro_vertex));
	for (index = 0; index < streams && !pipeline->key.listed; index++)
		if (stream_strides[index])
			ADDI(_r_stream0 + index, _r_stream0 + index, stream_strides[index]);
	emit(0x42000000UL | (((loop - code.used) * 4) & 0xfffc)); /* bdnz */

	for (index = 14; index < 32; index++)
		LFD(index, FRAME_SAVED_FLOAT + (index - 14) * 8, 1);
	D_FORM(46, 14, 1, FRAME_SAVED_GENERAL); /* lmw */
	ADDI(1, 1, FRAME_SIZE);
	emit(0x4E800020UL); /* blr */
	if (code.failed || code.used - loop > 8000)
	{
		code.used = start;
		return;
	}
	code_flush(code.memory + start, (code.used - start) * 4);
	pipeline->code = code.memory + start;
}

static void code_run(const struct pipeline *pipeline, const struct retro_vertex_program *program,
	const struct retro_pipeline_draw *draw, const float *constants, const float *uniforms, unsigned long count,
	struct retro_vertex *out)
{
	struct code_arguments arguments;
	int seen[MAXIMUM_STREAMS], streams = 0, index, other;

	arguments.uniforms = uniforms;
	arguments.out = out;
	arguments.constants = constants;
	arguments.count = count;
	arguments.bytes = byte_values;
	arguments.packed = packed_values;
	arguments.packed_z = packed_z_values;
	arguments.list = draw->list;
	for (index = 0; index < (int)program->element_count; index++)
	{
		if (!(pipeline->key.elements & (1UL << index)))
			continue;
		for (other = 0; other < streams; other++)
			if (seen[other] == program->elements[index].stream)
				break;
		if (other < streams)
			continue;
		seen[streams] = program->elements[index].stream;
		arguments.streams[streams++] = draw->bases[index] - program->elements[index].offset;
	}
	{
#ifdef macintosh
		/* (a function is its code's address and its table of contents) */
		void *vector[2];

		vector[0] = pipeline->code;
		vector[1] = NULL;
		__asm__ volatile("" : : : "memory");
		((void (*)(const struct code_arguments *))(void *)vector)(&arguments);
#else
		((void (*)(const struct code_arguments *))pipeline->code)(&arguments);
#endif
	}
}

#else

static void code_make(struct pipeline *pipeline, const struct retro_vertex_program *program, const unsigned long *strides)
{
	(void)pipeline;
	(void)program;
	(void)strides;
}

#endif

/* ---------- the draw */

static void check(const struct pipeline *pipeline, const struct retro_vertex *made, const struct retro_vertex *plain,
	unsigned long count)
{
	static unsigned long reported, checked;
	unsigned long vertex;
	int index;

	for (vertex = 0; vertex < count; vertex++)
	{
		for (index = 0; index < pipeline->output_count; index++)
		{
			const struct output *output = &pipeline->outputs[index];
			const unsigned char *a = (const unsigned char *)&made[vertex] + output->offset;
			const unsigned char *b = (const unsigned char *)&plain[vertex] + output->offset;
			float x = output->byte ? *a : *(const float *)a, y = output->byte ? *b : *(const float *)b;
			float size = fabsf(x) + fabsf(y);

			if (output->byte ? fabsf(x - y) > 1.0f : !(fabsf(x - y) <= size * 0.002f + 0.002f))
			{
				if (reported++ < 40)
					platform_log("pipeline check: program %08lx shader %08lx vertex %lu of %lu, at %d: %g, plain %g",
						pipeline->key.program_id, pipeline->key.shader, vertex, count, output->offset, x, y);
				return;
			}
		}
	}
	checked += count;
	if (checked / 1000000 != (checked - count) / 1000000)
		platform_log("pipeline check: %lu vertices compared, %lu draws differ", checked, reported);
}

static unsigned long mixed(unsigned long hash, unsigned long value)
{
	return (hash ^ value) * 16777619UL ^ (hash >> 15);
}

const struct retro_pipeline_result *retro_pipeline_run(const struct retro_vertex_program *program,
	const struct retro_vertex_state *state, const struct retro_pipeline_draw *draw, unsigned long textures,
	unsigned long stages, unsigned long count, struct retro_vertex *out)
{
	static float uniforms[MAXIMUM_NODES];
	static float attributes[(RETRO_ATTRIBUTE_COUNT + 2) * 4];
	static int checking = -1;
	struct pipeline_key key;
	struct pipeline *pipeline, **bucket;
	unsigned long hash = 2166136261UL;
	int index;

	tables_make();
	memset(&key, 0, sizeof(key));
	key.program = program;
	key.program_id = program->id;
	key.shader = stages == STAGES_JUDGE ? 0 : retro_pixel_hash();
	key.textures = textures;
	key.stages = stages;
	key.layout = program->element_count;
	key.listed = draw->list != NULL;
	if (stages != STAGES_JUDGE)
	{
		memcpy(key.attribute_zeros, draw->zeros, sizeof(key.attribute_zeros));
		memcpy(key.attribute_ones, draw->ones, sizeof(key.attribute_ones));
	}
	for (index = 0; index < (int)program->element_count; index++)
	{
		if (draw->bases[index])
		{
			key.elements |= 1UL << index;
			key.strides = mixed(key.strides, draw->strides[index]);
		}
		key.layout = mixed(key.layout, (unsigned long)program->elements[index].type << 24 |
			(unsigned long)program->elements[index].reg << 16 | program->elements[index].offset);
	}
	/* (which constants a program reads, kept for the last program) */
	{
		static struct
		{
			const struct retro_vertex_program *program;
			unsigned long id;
			struct constant_bits read;
		} last[64];
		unsigned long at = program->id % 64;
		const float *constants = state->constants[0];
		int word;

		if (last[at].program != program || last[at].id != program->id)
		{
			last[at].program = program;
			last[at].id = program->id;
			constants_read(program, &last[at].read);
		}
		memset(&zero_constants, 0, sizeof(zero_constants));
		/* (one vertex: a pipeline for each way its lights are out would take
		longer to make than it ever saves) */
		for (word = stages == STAGES_JUDGE ? RETRO_CONSTANT_COUNT / 8 : 0; word < RETRO_CONSTANT_COUNT / 8; word++)
		{
			unsigned long bits = last[at].read.bits[word], zeros = 0;

			for (; bits; bits &= bits - 1)
				if (constants[word * 32 + __builtin_ctzl(bits)] == 0.0f)
					zeros |= bits & (0 - bits);
			if (zeros)
			{
				zero_constants.bits[word] = zeros;
				key.zeros[0] = mixed(key.zeros[0] + (unsigned long)word, zeros);
				key.zeros[1] = (key.zeros[1] ^ zeros) * 2654435761UL + (unsigned long)word;
			}
		}
	}
	hash = mixed(hash, key.zeros[0]);
	hash = mixed(hash, (unsigned long)program >> 4);
	hash = mixed(hash, key.program_id);
	hash = mixed(hash, key.shader);
	hash = mixed(hash, key.textures);
	hash = mixed(hash, key.stages << 1 | key.listed);
	hash = mixed(hash, key.attribute_zeros[0] ^ key.attribute_zeros[1] << 1);
	hash = mixed(hash, key.attribute_ones[0] ^ key.attribute_ones[1] << 1);
	hash = mixed(hash, key.elements ^ key.strides ^ key.layout);
	bucket = &buckets[hash % PIPELINE_BUCKETS];
	for (pipeline = *bucket; pipeline; pipeline = pipeline->next)
		if (!memcmp(&pipeline->key, &key, sizeof(key)))
			break;
	if (!pipeline)
	{
		if (pipeline_count >= MAXIMUM_PIPELINES)
			pipelines_clear();
		if (!(pipeline = pipeline_build(&key, draw->strides)))
			return NULL;
		pipeline->next = *bucket;
		*bucket = pipeline;
		pipeline_count++;
		if (pipeline_count % 32 == 0)
			platform_log("vertex pipelines: %lu", pipeline_count);
	}
	pipeline->used = ++pipeline_runs;
	if (pipeline->failed)
		return NULL;

	shader_constants_read();
	memcpy(attributes, draw->attributes, RETRO_ATTRIBUTE_COUNT * 4 * sizeof(float));
	for (index = 0; index < 3; index++)
	{
		float center = index == 0 ? 0.5f + state->screen_offset : index == 1 ? 0.5f : 0.0f;

		attributes[RETRO_ATTRIBUTE_COUNT * 4 + index] = state->viewport_scale[index] != 0.0f ? state->viewport_scale[index] :
			1.0f;
		attributes[(RETRO_ATTRIBUTE_COUNT + 1) * 4 + index] = state->viewport_offset[index] - center;
	}
	uniforms_run(pipeline, state->constants[0], attributes, uniforms);
	if (pipeline->result.color_uniform)
		for (index = 0; index < 4; index++)
			pipeline->result.color[index] = (unsigned char)uniforms[pipeline->color[index]];

	if (checking < 0)
		checking = getenv("HALO_RETRO_CHECK") != NULL;
#ifdef PIPELINE_POWERPC
	if (pipeline->code && pipeline->code_generation != code.generation)
		code_make(pipeline, program, draw->strides);
	if (pipeline->code)
	{
		code_run(pipeline, program, draw, state->constants[0], uniforms, count, out);
		if (checking)
		{
			struct retro_vertex *plain = malloc(count * sizeof(*plain));

			if (plain)
			{
				batches_run(pipeline, draw, state->constants[0], uniforms, count, plain);
				check(pipeline, out, plain, count);
				free(plain);
			}
		}
		return &pipeline->result;
	}
#endif
	batches_run(pipeline, draw, state->constants[0], uniforms, count, out);
	(void)check;
	return &pipeline->result;
}

BOOL retro_pipeline_judge(const struct retro_vertex_program *program, const struct retro_vertex_state *state,
	const struct retro_pipeline_draw *draw, struct retro_vertex *out)
{
	int component;

	if (!retro_pipeline_run(program, state, draw, 0, STAGES_JUDGE, 1, out))
		return FALSE;
	for (component = 0; component < 4; component++)
	{
		out->diffuse[component] = (unsigned char)(out->texture[0][component] * 255.0f + 0.5f);
		out->specular[component] = (unsigned char)(out->texture[1][component] * 255.0f + 0.5f);
	}
	out->fog = out->texture[2][0];
	return TRUE;
}
