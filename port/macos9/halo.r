/* the program's code fragment, its memory and its version */
#define CFRAG_NAME "Halo"
#include "Processes.r"
#include "CodeFragments.r"
#include "MacTypes.r"

resource 'cfrg' (0) {
	{
		kPowerPCCFragArch, kIsCompleteCFrag, kNoVersionNum, kNoVersionNum,
		/* (the main thread's stack) */
		0x100000, kNoAppSubFolder,
		kApplicationCFrag, kDataForkCFragLocator, kZeroOffset, kCFragGoesToEOF,
		CFRAG_NAME
	}
};

/* the program's own heap: its global data (some 40 MB), what the C library
gives and OpenGL's. The 88 MB window is asked of the memory no program has
(port/macos9/src/window.c), or fits here too when this is made larger in the
Finder's Get Info */
resource 'SIZE' (-1) {
	reserved,
	acceptSuspendResumeEvents,
	reserved,
	canBackground,
	doesActivateOnFGSwitch,
	backgroundAndForeground,
	dontGetFrontClicks,
	ignoreChildDiedEvents,
	is32BitCompatible,
	notHighLevelEventAware,
	onlyLocalHLEvents,
	notStationeryAware,
	dontUseTextEditServices,
	reserved,
	reserved,
	reserved,
	96 * 1024 * 1024,
	64 * 1024 * 1024
};

resource 'vers' (1) {
	0x00, 0x01, development, 0x01, verUS,
	"0.0.1",
	"OpenCE for Mac OS 9"
};
