/*
STATE_TRACE.C

The world after each tick, for tools/bench_game.py's programs: linked in
front of objects_update (--wrap), it writes to the file HALO_STATE_TRACE
names a line a tick with the tick, the random seed, the number of objects and
a sum of every object's definition, position, velocity, facing and health;
and with HALO_STATE_TRACE_DETAIL="<first> <last>" each object's own numbers
at those ticks. Sums are of the numbers, not of their bytes, so programs of
either byte order that play the same write the same.
*/

#include "cseries.h"
#include "game/game.h"
#include "objects/objects.h"
#include "math/real_math.h"
#include "tag_files/tag_files.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

void __real_objects_update(void);

/* the host's (the game's fopen opens the Xbox's paths) */
int creat(char const *path, unsigned int mode);
int write(int file, void const *data, unsigned int size);

static int trace_file = -1;

static void trace(char const *format, ...)
{
	char line[1024];
	va_list arguments;
	int length;

	va_start(arguments, format);
	length = vsnprintf(line, sizeof(line), format, arguments);
	va_end(arguments);
	if (length > 0)
		write(trace_file, line, (unsigned int)(length < (int)sizeof(line) ? length : (int)sizeof(line) - 1));
}

static unsigned long add(unsigned long sum, unsigned long value)
{
	return (sum ^ value) * 16777619UL + (sum >> 15);
}

static unsigned long add_reals(unsigned long sum, real const *values, long count)
{
	while (count--)
	{
		unsigned long bits;

		memcpy(&bits, values++, sizeof(bits));
		/* (0 and -0 alike) */
		sum = add(sum, bits == 0x80000000UL ? 0 : bits);
	}
	return sum;
}

void __wrap_objects_update(void)
{
	static long first = 1, last = 0;
	struct object_iterator iterator;
	struct object_datum *object;
	unsigned long sum = 2166136261UL;
	long count = 0, tick;

	__real_objects_update();
	if (trace_file < 0)
	{
		char const *name = getenv("HALO_STATE_TRACE");
		char const *detail = getenv("HALO_STATE_TRACE_DETAIL");

		if (!name)
			return;
		trace_file = creat(name, 0644);
		if (detail)
			sscanf(detail, "%ld %ld", &first, &last);
	}
	tick = game_time_get();
	object_iterator_new(&iterator, NONE, 0);
	while ((object = object_iterator_next(&iterator)) != NULL)
	{
		unsigned long own = add(2166136261UL, object->definition_index);

		own = add_reals(own, &object->object.position.x, 3);
		own = add_reals(own, &object->object.translational_velocity.i, 3);
		own = add_reals(own, &object->object.forward.i, 3);
		own = add_reals(own, &object->object.up.i, 3);
		own = add_reals(own, &object->object.angular_velocity.i, 3);
		own = add_reals(own, &object->object.body_vitality, 1);
		own = add_reals(own, &object->object.shield_vitality, 1);
		sum = add(sum, own);
		count++;
		if (tick >= first && tick <= last)
		{
			trace("  %ld %08lx %s (%.9g %.9g %.9g) v(%.9g %.9g %.9g) f(%.9g %.9g %.9g) u(%.9g %.9g %.9g) "
				"a(%.9g %.9g %.9g) h%.9g/%.9g\n",
				tick, iterator.index, tag_get_name(object->definition_index),
				object->object.position.x, object->object.position.y, object->object.position.z,
				object->object.translational_velocity.i, object->object.translational_velocity.j,
				object->object.translational_velocity.k, object->object.forward.i, object->object.forward.j,
				object->object.forward.k, object->object.up.i, object->object.up.j, object->object.up.k,
				object->object.angular_velocity.i, object->object.angular_velocity.j,
				object->object.angular_velocity.k, object->object.body_vitality, object->object.shield_vitality);
		}
	}
	trace("%ld seed %08lx objects %ld sum %08lx\n", tick, *get_global_random_seed_address(), count, sum);
}
