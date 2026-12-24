/*
WINDOW.C

The memory window (port/linux/src/platform.h): what the Xbox shows of its
physical memory, a block of this program's on Mac OS 9. It is the largest
block the game has, too large for a program's own heap to be sure of, so it
is asked of the memory no program has (temporary memory) first.
*/

#include <stdlib.h>
#include <unistd.h>

#ifdef macintosh
#include <MacMemory.h>
#include <SDL3/SDL.h>
#endif

#define PAGE_SIZE_BYTES 0x1000UL

unsigned long halo_port_window_base;

int macos9_window_allocate(unsigned long size)
{
	char *block = NULL;

#ifdef macintosh
	OSErr error;
	Handle handle = TempNewHandle((long)(size + PAGE_SIZE_BYTES), &error);

	if (handle)
	{
		HLockHi(handle);
		block = *handle;
	}
#endif
	if (!block)
		block = malloc(size + PAGE_SIZE_BYTES);
	if (!block)
	{
#ifdef macintosh
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Halo", "There is not enough memory for Halo.\n\nIt takes 96 MB "
			"for itself and 88 MB beside it: a Mac with 256 MB. Quit the other programs, or turn on virtual memory in "
			"the Memory control panel, and start it again.", NULL);
		_exit(1);
#endif
		return 0;
	}
	halo_port_window_base = ((unsigned long)block + PAGE_SIZE_BYTES - 1) & ~(PAGE_SIZE_BYTES - 1);
	return 1;
}
