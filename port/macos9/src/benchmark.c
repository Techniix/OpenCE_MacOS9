/*
BENCHMARK.C

The Mac's side of the benchmark (port/retro_gl/src/retro_benchmark.c): the
document "Halo Benchmark", which begins it when the Finder opens the game with
it; what this Mac is, for the report; and what is said before and after.
*/

#include <Multiverse.h>
#include <SDL3/SDL.h>

#include <stdlib.h>
#include <string.h>

#include "application.h"

enum
{
	/* the document's kind (halo.r) */
	BENCHMARK_DOCUMENT = 'HBCH',
	/* as application.c's */
	HANDLER_PARAMETERS = 0x0FE0,
	POWERPC_CODE = 1,
	/* how long the Finder is given to say what it opened, in sixtieths */
	FINDER_WAIT = 90,
	/* Folders.h's kOnSystemDisk */
	SYSTEM_DISK = -32768,
};

void macos9_screen_restore(void);

/* ---------- the document */

static int finder_said, document_opened;

static pascal OSErr opened_alone(const AppleEvent *event, AppleEvent *reply, long reference)
{
	(void)event;
	(void)reply;
	(void)reference;
	finder_said = 1;
	return noErr;
}

static pascal OSErr opened_with_documents(const AppleEvent *event, AppleEvent *reply, long reference)
{
	AEDescList list;
	int32_t count = 0, index;

	(void)reply;
	(void)reference;
	finder_said = 1;
	if (AEGetParamDesc((AERecord *)event, '----', 'list', &list) != noErr)
		return noErr;
	AECountItems(&list, &count);
	for (index = 1; index <= count; index++)
	{
		FSSpec file;
		FInfo information;
		AEKeyword keyword;
		DescType type;
		int32_t size;

		if (AEGetNthPtr(&list, index, 'fss ', &keyword, &type, &file, sizeof(file), &size) == noErr &&
			FSpGetFInfo(&file, &information) == noErr && information.fdType == BENCHMARK_DOCUMENT)
		{
			document_opened = 1;
		}
	}
	AEDisposeDesc(&list);
	return noErr;
}

/* before the settings are read, as the benchmark has its own */
void macos9_benchmark_ask(void)
{
	static const SDL_MessageBoxButtonData buttons[2] = {
		{ SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Start" },
		{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel" },
	};
	SDL_MessageBoxData data;
	unsigned long started = TickCount();
	int button = 0;

	AEInstallEventHandler('aevt', 'oapp', (AEEventHandlerUPP)NewRoutineDescriptor((ProcPtr)opened_alone, HANDLER_PARAMETERS,
		POWERPC_CODE), 0, false);
	AEInstallEventHandler('aevt', 'odoc', (AEEventHandlerUPP)NewRoutineDescriptor((ProcPtr)opened_with_documents,
		HANDLER_PARAMETERS, POWERPC_CODE), 0, false);
	while (!finder_said && TickCount() - started < FINDER_WAIT)
	{
		EventRecord event;

		if (WaitNextEvent(highLevelEventMask, &event, 2, NULL) && event.what == kHighLevelEvent)
			AEProcessAppleEvent(&event);
	}
	if (!document_opened)
		return;
	memset(&data, 0, sizeof(data));
	data.flags = SDL_MESSAGEBOX_INFORMATION;
	data.title = "Halo Benchmark";
	data.message = "Halo will measure this Mac and play a few scenes by itself. It takes 5 to 20 minutes. Please leave the Mac "
		"alone until it says it is done. Command-Q stops it.\n"
		"It writes one file beside the game, Halo Report.txt: this Mac's model, system and graphics card, the times it "
		"measured, and small pictures of the scenes. Nothing is sent anywhere.";
	data.numbuttons = 2;
	data.buttons = buttons;
	if (!SDL_ShowMessageBox(&data, &button) || button != 1)
		ExitToShell();
	setenv("HALO_BENCHMARK", "1", 1);
	/* the same frames on every Mac, as fast as they come */
	setenv("HALO_FIXED_STEP", "1", 1);
	setenv("HALO_NO_VSYNC", "1", 1);
	setenv("HALO_DISPLAY_MODE", "fullscreen", 1);
	setenv("HALO_RESOLUTION", "640x480", 1);
	setenv("HALO_RESOLUTION_SCALING", "native", 1);
	setenv("HALO_OLD_CARD_DETAIL", "auto", 1);
	setenv("HALO_TEXTURE_MEMORY", "0", 1);
}

/* ---------- this Mac */

typedef void (*report_line)(const char *format, ...);

/* the model as its firmware has it ("PowerMac3,1"): the Name Registry's, which
is looked up as OpenGL is */
static void model_describe(report_line line)
{
	struct entry
	{
		unsigned long contents[4];
	} tree;
	static const char *const properties[] = { "model", "compatible" };
	ConnectionID library;
	Ptr main_address;
	Str255 error_name;
	SymClass kind;
	Ptr begin = NULL, look_up = NULL, get = NULL;
	int index;

	if (GetSharedLibrary("\pNameRegistryLib", 'pwpc', 1, &library, &main_address, error_name) != noErr ||
		FindSymbol(library, "\pRegistryEntryIDInit", &begin, &kind) != noErr ||
		FindSymbol(library, "\pRegistryCStrEntryLookup", &look_up, &kind) != noErr ||
		FindSymbol(library, "\pRegistryPropertyGet", &get, &kind) != noErr)
		return;
	((long (*)(struct entry *))begin)(&tree);
	if (((long (*)(const struct entry *, const char *, struct entry *))look_up)(NULL, "Devices:device-tree", &tree))
		return;
	for (index = 0; index < 2; index++)
	{
		char value[128];
		unsigned long size = sizeof(value) - 1, at;

		memset(value, 0, sizeof(value));
		if (((long (*)(const struct entry *, const char *, void *, unsigned long *))get)(&tree, properties[index], value, &size))
			continue;
		/* (several names, each ended by a zero) */
		for (at = 0; at + 1 < size; at++)
			if (!value[at])
				value[at] = ' ';
		line("mac_%s %s", properties[index], value);
	}
}

static int mentions(const unsigned char *name, const char *word)
{
	size_t length = strlen(word);
	int index;

	for (index = 1; index + (int)length <= name[0] + 1; index++)
		if (!strncasecmp((const char *)name + index, word, length))
			return 1;
	return 0;
}

static int bytes_read(short file, long at, void *to, long size)
{
	long count = size;

	return SetFPos(file, fsFromStart, at) == noErr && FSRead(file, &count, to) == noErr && count == size;
}

/* the short version in a file's 'vers' 1, read as plain bytes: many of
these files are the system's own, open already, and the Resource Manager may
give that one again, to be closed by mistake */
static void version_read(short volume, long folder, const unsigned char *name, char *version, int size)
{
	/* (the starts of the resources and of their map, and their lengths) */
	long header[4], place;
	unsigned short type_count, list[4], reference[6];
	unsigned long types, index, count, at;
	unsigned char text[256];
	short file;

	version[0] = 0;
	if (HOpenRF(volume, folder, name, fsRdPerm, &file) != noErr)
		return;
	if (bytes_read(file, 0, header, sizeof(header)) && bytes_read(file, header[1] + 24, &type_count, 2) &&
		bytes_read(file, header[1] + 28, &count, 2))
	{
		types = header[1] + type_count;
		count = (count >> 16) + 1 & 0xffff;
		for (index = 0; index < count && bytes_read(file, types + 2 + index * 8, list, sizeof(list)); index++)
		{
			if (((unsigned long)list[0] << 16 | list[1]) != 'vers')
				continue;
			for (at = 0; at <= list[2] && bytes_read(file, types + list[3] + at * 12, reference, sizeof(reference)); at++)
			{
				if (reference[0] != 1)
					continue;
				/* (its length, four numbers, the region, and the text) */
				place = header[0] + ((long)(reference[2] & 0xff) << 16 | reference[3]) + 4 + 6;
				if (bytes_read(file, place, text, 1) && text[0] < size && bytes_read(file, place + 1, version, text[0]))
					version[text[0]] = 0;
				break;
			}
			break;
		}
	}
	FSClose(file);
}

/* the graphics card's and OpenGL's extensions, with their versions */
static void extensions_describe(report_line line)
{
	static const char *const words[] = { "OpenGL", "ATI", "NVIDIA", "3dfx", "Voodoo", "RAVE", "QuickDraw 3D", "InputSprocket",
		"USB", "CarbonLib", "Open Transport" };
	short volume;
	int32_t folder;
	int index, word;

	if (FindFolder(SYSTEM_DISK, 'extn', false, &volume, &folder) != noErr)
		return;
	for (index = 1; index < 2000; index++)
	{
		CInfoPBRec block;
		Str255 name;
		char text[256], version[32];

		memset(&block, 0, sizeof(block));
		name[0] = 0;
		block.hFileInfo.ioNamePtr = name;
		block.hFileInfo.ioVRefNum = volume;
		block.hFileInfo.ioDirID = folder;
		block.hFileInfo.ioFDirIndex = (short)index;
		if (PBGetCatInfoSync(&block) != noErr)
			break;
		if (block.hFileInfo.ioFlAttrib & 16)
			continue;
		for (word = 0; word < (int)(sizeof(words) / sizeof(words[0])) && !mentions(name, words[word]); word++)
			;
		if (word == (int)(sizeof(words) / sizeof(words[0])))
			continue;
		version_read(volume, folder, name, version, sizeof(version));
		memcpy(text, name + 1, name[0]);
		text[name[0]] = 0;
		line("extension %s: %s", text, version);
	}
}

void macos9_benchmark_machine(report_line line)
{
	long value = 0, version = 0;
	GDHandle device;

	Gestalt('mach', &value);
	line("mac_machine %ld", value);
	model_describe(line);
	Gestalt('sysv', &version);
	line("mac_os %lx.%lx.%lx", version >> 8 & 0xff, version >> 4 & 15, version & 15);
	value = 0;
	Gestalt('cput', &value);
	line("processor %lx", value);
	value = 0;
	Gestalt('pclk', &value);
	line("processor_mhz %lu", (unsigned long)value / 1000000);
	value = 0;
	Gestalt('bclk', &value);
	line("bus_mhz %lu", (unsigned long)value / 1000000);
	value = 0;
	Gestalt('ram ', &value);
	line("memory_mb %ld", value >> 20);
	value = 0;
	Gestalt('lram', &value);
	line("memory_with_virtual_mb %ld", value >> 20);
	value = 0;
	Gestalt('vm  ', &value);
	line("virtual_memory %s", value & 1 ? "on" : "off");
	line("memory_free_kb own %ld system %ld", (long)FreeMem() / 1024, (long)TempFreeMem() / 1024);
	for (device = GetDeviceList(); device; device = GetNextDevice(device))
	{
		Rect place = (**device).gdRect;

		line("screen %d %d at %d bits%s", place.right - place.left, place.bottom - place.top, (**(**device).gdPMap).pixelSize,
			device == GetMainDevice() ? ", the main one" : "");
	}
	extensions_describe(line);
}

/* ---------- the report */

void macos9_benchmark_settle(void)
{
	FlushVol(NULL, 0);
}

void macos9_benchmark_done(int complete)
{
	(void)complete;
	macos9_screen_restore();
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Halo Benchmark", "Done. The report is Halo Report.txt, beside the "
		"game.\n\nPlease send it: on any computer, open github.com/Techniix/OpenCE_MacOS9/issues, choose New issue, Report from a "
		"Mac, and drag the file there. Thank you!", NULL);
}
