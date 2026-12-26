/*
PROFILE_SECTIONS.H

The profiling build's CPU sections around the game's steps (configure.py
--profile, port/linux/src/profile_trace.c), and the benchmark's in the builds
for old cards: in a normal build each wraps its statement and leaves nothing
else.
*/

#ifndef __PROFILE_SECTIONS_H
#define __PROFILE_SECTIONS_H

#ifdef HALO_PROFILE

#include "cseries/profile.h"

/* these macros leave no tokens in a normal build: call sites have no trailing
semicolon. a call site may be an unbraced if-branch: in a normal build
profile_scope is the statement alone. */
#define PROFILE_SECTION(variable, name) static struct profile_section variable = { name, NONE, TRUE };
#define profile_scope_enter(variable) profile_enter(variable)
#define profile_scope_exit(variable) profile_exit(variable)
#define profile_scope(variable, statement) { profile_enter(variable) statement profile_exit(variable) }

#elif defined(HALO_BENCHMARK)

/* the benchmark's (port/retro_gl/src/retro_benchmark.c): what each section
takes, added up while a scene is measured, and a test of one variable
otherwise */
struct benchmark_section
{
	const char *name;
	struct benchmark_section *next;
	unsigned long long started, time;
	unsigned long count;
	int listed;
};

extern int benchmark_measuring;
void benchmark_section_enter(struct benchmark_section *section);
void benchmark_section_exit(struct benchmark_section *section);

#define PROFILE_SECTION(variable, name) static struct benchmark_section variable = { name };
#define profile_scope_enter(variable) { if (benchmark_measuring) benchmark_section_enter(&variable); }
#define profile_scope_exit(variable) { if (variable.started) benchmark_section_exit(&variable); }
#define profile_scope(variable, statement) { profile_scope_enter(variable) statement profile_scope_exit(variable) }

#else

#define PROFILE_SECTION(variable, name)
#define profile_scope_enter(variable)
#define profile_scope_exit(variable)
#define profile_scope(variable, statement) statement

#endif

#endif
