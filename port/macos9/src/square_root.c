/*
SQUARE_ROOT.C

newlib's square roots work a bit at a time, some hundred and fifty
instructions; the processors here (all since the 603) have an estimate of the
reciprocal to five bits, of which Newton's steps make twice as many each.
*/

static double root(double value)
{
	double estimate, result;

	/* (nothing, less than nothing and what is not a number) */
	if (!(value > 0.0))
		return value == 0.0 ? value : (value - value) / (value - value);
	if (value > 1.7976931348623157e308)
		return value;
	__asm__("frsqrte %0,%1" : "=d"(estimate) : "d"(value));
	estimate *= 1.5 - 0.5 * value * estimate * estimate;
	estimate *= 1.5 - 0.5 * value * estimate * estimate;
	estimate *= 1.5 - 0.5 * value * estimate * estimate;
	result = value * estimate;
	return result + 0.5 * estimate * (value - result * result);
}

double __ieee754_sqrt(double value)
{
	return root(value);
}

float __ieee754_sqrtf(float value)
{
	return (float)root(value);
}
