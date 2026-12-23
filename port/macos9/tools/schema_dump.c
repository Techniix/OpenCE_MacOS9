/*
SCHEMA_DUMP.C

Prints the tag validator's schemas (port/linux/game/tag_schema_*.c), whose
offsets and sizes are the compiler's own of the game's structures, for
check_layouts.py to compare the converter's layouts with.

One line each: "definition <address> <name> <size>", then its fields,
"field <type> <offset> <size> <count> <definition address or 0> <name>", and
last "group <tag> <definition address>".
*/

#include "cseries.h"
#include "tag_schema.h"

#undef printf
int printf(char const *format, ...);

#define MAXIMUM_DEFINITIONS 2048

static struct tag_schema_definition const *definitions[MAXIMUM_DEFINITIONS];
static long definition_count;

static void dump(
	struct tag_schema_definition const *definition)
{
	struct tag_schema_field const *field;
	long index;

	for (index = 0; index < definition_count; index++)
	{
		if (definitions[index] == definition)
			return;
	}
	if (definition_count == MAXIMUM_DEFINITIONS)
		return;
	definitions[definition_count++] = definition;
	printf("definition %lx %s %ld\n", (unsigned long)definition, definition->name, (long)definition->size);
	for (field = definition->fields; field->type != _tag_schema_terminator; field++)
	{
		if (field->type == _tag_schema_check)
			continue;
		printf("field %d %ld %d %d %lx %s\n", field->type, (long)field->offset, field->size, field->count,
			field->type == _tag_schema_block || field->type == _tag_schema_struct ?
				(unsigned long)field->definition : 0UL,
			field->name ? field->name : "-");
	}
	for (field = definition->fields; field->type != _tag_schema_terminator; field++)
	{
		if ((field->type == _tag_schema_block || field->type == _tag_schema_struct) && field->definition)
			dump(field->definition);
	}

	return;
}

int main(
	void)
{
	struct tag_schema_group const *const *list;

	for (list = tag_schema_group_lists; *list; list++)
	{
		struct tag_schema_group const *group;

		for (group = *list; group->group_tag; group++)
		{
			if (group->definition)
				dump(group->definition);
			printf("group %lx %lx\n", group->group_tag, (unsigned long)group->definition);
		}
	}

	return 0;
}
