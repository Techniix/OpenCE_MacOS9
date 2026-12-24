/*
64BIT_MATH.C

symbols in this file:
0006E5B0 00a0:
	_add64 (0000)
0006E650 0090:
	_code_0006e650 (0000)
0006E6E0 0060:
	_subtract64 (0000)
0006E740 0140:
	_multiply64 (0000)
0006E880 0120:
	_divide64 (0000)
002555F0 0011:
	??_C@_0BB@DKGDPHMB@a?5?$CG?$CG?5b?5?$CG?$CG?5result?$AA@ (0000)
00255604 002e:
	??_C@_0CO@LBKBEIL@c?3?2halo?2SOURCE?2bungie_net?2common@ (0000)
00255634 000c:
	??_C@_0M@DAFMGHCE@a?5?$CG?$CG?5result?$AA@ (0000)
00255640 0019:
	??_C@_0BJ@DCPIPMGA@numerator?5?$CG?$CG?5denominator?$AA@ (0000)
*/

/* ---------- headers */

#include "cseries.h"
#include "bungie_net/common/64bit_math.h"

/* ---------- constants */

/* ---------- macros */

/* port: a word of a quad word, the lowest first (January reads the words as a
little-endian machine has them) */
#ifdef HALO_BIG_ENDIAN
#define QWORD_WORD(qword_value, index) qword_value words[3 - (index)]
#else
#define QWORD_WORD(qword_value, index) qword_value words[index]
#endif

/* ---------- structures */

/* ---------- prototypes */

static void negate64(
	struct qword_value const *a,
	struct qword_value *result);

/* ---------- globals */

/* port: four words, the lowest first, as a quad word and back */
static void words_to_qword(
	word const *words,
	struct qword_value *value)
{
	long i;

	for (i = 0; i < 4; i++)
		QWORD_WORD(value->, i) = words[i];

	return;
}

static void words_from_qword(
	struct qword_value const *value,
	word *words)
{
	long i;

	for (i = 0; i < 4; i++)
		words[i] = QWORD_WORD(value->, i);

	return;
}

/* ---------- public code */

void add64(
	struct qword_value const *a,
	struct qword_value const *b,
	struct qword_value *result)
{
	long carry;
	long value;
	long i;

	match_assert("c:\\halo\\SOURCE\\bungie_net\\common\\64bit_math.c", 33, a && b && result);

	carry = 0;
	for (i = 0; i < 4; i++)
	{
		value = QWORD_WORD(a->, i) + QWORD_WORD(b->, i) + carry;
		if (value > 0xFFFF)
			carry = 1;
		else
			carry = 0;
		QWORD_WORD(result->, i) = (word)value;
	}

	return;
}

void subtract64(
	struct qword_value const *a,
	struct qword_value const *b,
	struct qword_value *result)
{
	struct qword_value negative_b;

	match_assert("c:\\halo\\SOURCE\\bungie_net\\common\\64bit_math.c", 79, a && b && result);

	negate64(b, &negative_b);
	add64(a, &negative_b, result);

	return;
}

void multiply64(
	struct qword_value const *a,
	struct qword_value const *b,
	struct qword_value *result)
{
	unsigned long accumulator[7] = { 0, 1, 2, 3, 4, 5, 6 };
	unsigned long product;
	unsigned long i;
	unsigned long j;

	match_assert("c:\\halo\\SOURCE\\bungie_net\\common\\64bit_math.c", 95, a && b && result);

	for (i = 0; i < 4; i++)
	{
		for (j = 0; j < 4; j++)
		{
			product = QWORD_WORD(a->, i) * QWORD_WORD(b->, j);
			accumulator[i + j] += product & 0xFFFF;
			accumulator[i + j + 1] += product >> 16;
		}
	}

	QWORD_WORD(result->, 0) = (word)accumulator[0];
	QWORD_WORD(result->, 1) = (word)accumulator[1];
	QWORD_WORD(result->, 2) = (word)accumulator[2];
	QWORD_WORD(result->, 3) = (word)accumulator[3];

	return;
}

void divide64(
	struct qword_value const *numerator,
	struct qword_value const *denominator,
	struct qword_value *quotient,
	struct qword_value *remainder)
{
	word work[8];
	struct qword_value current;
	struct qword_value difference;
	unsigned long carry;
	unsigned long i;
	unsigned long bit;

	match_assert("c:\\halo\\SOURCE\\bungie_net\\common\\64bit_math.c", 124, numerator && denominator);

	for (i = 0; i < 4; i++)
	{
		work[i] = QWORD_WORD(denominator->, i);
		work[i + 4] = 0;
	}

	for (bit = 0; bit < 64; bit++)
	{
		carry = 0;
		for (i = 0; i < 8; i++)
		{
			carry += 2 * work[i];
			work[i] = (word)carry;
			carry >>= 16;
		}

		words_to_qword(&work[4], &current);
		subtract64(&current, numerator, &difference);
		if (!(QWORD_WORD(difference., 3) & 0x8000))
		{
			words_from_qword(&difference, &work[4]);
			work[0]++;
		}
	}

	if (quotient)
		words_to_qword(&work[0], quotient);
	if (remainder)
		words_to_qword(&work[4], remainder);

	return;
}

/* ---------- private code */

static void negate64(
	struct qword_value const *a,
	struct qword_value *result)
{
	unsigned long carry = 0;

	match_assert("c:\\halo\\SOURCE\\bungie_net\\common\\64bit_math.c", 58, a && result);

	QWORD_WORD(result->, 0) = (word)-QWORD_WORD(a->, 0);
	if (QWORD_WORD(a->, 0))
		carry = 1;
	QWORD_WORD(result->, 1) = (word)-(QWORD_WORD(a->, 1) + carry);
	if (QWORD_WORD(a->, 1))
		carry = 1;
	QWORD_WORD(result->, 2) = (word)-(QWORD_WORD(a->, 2) + carry);
	if (QWORD_WORD(a->, 2))
		carry = 1;
	QWORD_WORD(result->, 3) = (word)-(QWORD_WORD(a->, 3) + carry);

	return;
}
