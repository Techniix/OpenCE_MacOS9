/*
MEMORY_WATCH.C

Write tracking for the memory the renderer caches
(port/linux/src/memory_watch.c's interface) without page protection, which
Mac OS 9 has not. The writes are those announced: the file layer's reads,
the Direct3D locks, blocks given and taken back. A write through a pointer
kept from a lock is not seen; hashing the pages each frame, as the web build
does, would see it, and costs more than the machines of the time have.
*/

#include "platform.h"

#define WATCH_PAGE_SIZE 0x1000UL
#define WATCH_PAGE_COUNT (PLATFORM_CONTIGUOUS_SIZE / WATCH_PAGE_SIZE)

static unsigned long page_generation[WATCH_PAGE_COUNT];
static unsigned long current_generation = 1;

/* the pages of a range of the window; FALSE if it is not in it */
static BOOL watch_pages(unsigned long address, unsigned long size, unsigned long *first, unsigned long *last)
{
	unsigned long start = address - PLATFORM_CONTIGUOUS_BASE;

	if (!size || !platform_is_contiguous((void *)address))
		return FALSE;
	*first = start / WATCH_PAGE_SIZE;
	*last = (start + size - 1) / WATCH_PAGE_SIZE;
	if (*last >= WATCH_PAGE_COUNT)
		*last = WATCH_PAGE_COUNT - 1;
	return TRUE;
}

void memory_watch_initialize(void)
{
}

void memory_watch_protect(unsigned long address, unsigned long size)
{
	(void)address;
	(void)size;
}

unsigned long memory_watch_generation(unsigned long address, unsigned long size)
{
	unsigned long page, last, newest = 0;

	if (!watch_pages(address, size, &page, &last))
		return 0;
	for (; page <= last; page++)
	{
		if (page_generation[page] > newest)
			newest = page_generation[page];
	}
	return newest;
}

unsigned long memory_watch_serial(void)
{
	return current_generation;
}

void memory_watch_prepare_write(void *address, unsigned long size)
{
	unsigned long page, last;

	if (!watch_pages((unsigned long)address, size, &page, &last))
		return;
	current_generation++;
	for (; page <= last; page++)
		page_generation[page] = current_generation;
}

void memory_watch_forget(void *address, unsigned long size)
{
	memory_watch_prepare_write(address, size);
}

void memory_watch_begin_frame(void)
{
}
