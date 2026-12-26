/* the program's code fragment, its memory and its version */
#define CFRAG_NAME "Halo"
#include "Processes.r"
#include "CodeFragments.r"
#include "MacTypes.r"
#include "Finder.r"
#include "icon.r"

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
	isHighLevelEventAware,
	onlyLocalHLEvents,
	notStationeryAware,
	dontUseTextEditServices,
	reserved,
	reserved,
	reserved,
	96 * 1024 * 1024,
	64 * 1024 * 1024
};

/* its icon, for the Finder: 'HalO' is the program's signature */
data 'HalO' (0) {
	$"00"
};

resource 'FREF' (128) {
	'APPL', 0, ""
};

/* the document that begins the benchmark (src/benchmark.c) */
resource 'FREF' (129) {
	'HBCH', 1, ""
};

resource 'BNDL' (128) {
	'HalO', 0,
	{
		'ICN#', { 0, 128, 1, 129 };
		'FREF', { 0, 128, 1, 129 }
	}
};

resource 'vers' (1) {
	0x00, 0x30, beta, 0x02, verUS,
	"0.3b2",
	"0.3b2, OpenCE for Mac OS 9"
};

resource 'vers' (2) {
	0x00, 0x30, beta, 0x02, verUS,
	"0.3b2",
	"Halo: Combat Evolved for Mac OS 9"
};
