/*
APPLICATION.C

What a Mac program has around its window: the Apple menu with the About box,
the File menu with Quit, and the Finder's request to quit (Shut Down and
Restart ask every program so). The game has the whole screen as a rule: the
menus are there when it plays in a window, and while another program is in
front.
*/

#include <Multiverse.h>

#include <string.h>

#include "application.h"

enum
{
	MENU_APPLE = 128,
	MENU_FILE = 129,
	ITEM_ABOUT = 1,
	ITEM_QUIT = 1,

	ABOUT_WIDTH = 440,
	ABOUT_HEIGHT = 176,
	ABOUT_MARGIN = 24,
	ABOUT_ICON = 128,

	ICON_FAMILY = 128,
	FONT_GENEVA = 3,
	FONT_CHARCOAL = 0,

	/* MixedMode.h's words for a Pascal function of three longs that gives a
	short, and for PowerPC code */
	HANDLER_PARAMETERS = 0x0FE0,
	POWERPC_CODE = 1,
};

static MenuHandle apple_menu;

/* ---------- the picture: the icon family's largest ('icns' 128: icon.r) */

static const unsigned char *family_part(const unsigned char *family, unsigned long type, long *size)
{
	long total = *(const long *)(family + 4), at = 8;

	while (at + 8 <= total)
	{
		long length = *(const long *)(family + at + 4);

		if (length < 8 || at + length > total)
			break;
		if (*(const unsigned long *)(family + at) == type)
		{
			*size = length - 8;
			return family + at + 8;
		}
		at += length;
	}
	return NULL;
}

/* a color at a time, by run lengths; over white where the mask is not full */
static void picture_unpack(const unsigned char *from, long size, const unsigned char *mask, unsigned char *pixels,
	long row_bytes)
{
	const unsigned char *end = from + size;
	int channel, at;

	from += 4;
	for (channel = 1; channel <= 3; channel++)
	{
		for (at = 0; at < ABOUT_ICON * ABOUT_ICON && from < end;)
		{
			int count = *from++;
			int run = count >= 128;

			count = run ? count - 125 : count + 1;
			for (; count > 0 && at < ABOUT_ICON * ABOUT_ICON && from < end; count--, at++)
			{
				pixels[at / ABOUT_ICON * row_bytes + at % ABOUT_ICON * 4 + channel] =
					(unsigned char)(255 - (255 - *from) * mask[at] / 255);
				if (!run)
					from++;
			}
			if (run)
				from++;
		}
	}
}

static void picture_draw(WindowPtr window, const Rect *place)
{
	Handle family = GetResource('icns', ICON_FAMILY);
	const unsigned char *colors, *mask;
	long colors_size, mask_size;
	Rect bounds;
	GWorldPtr world;

	if (!family)
		return;
	HLock(family);
	SetRect(&bounds, 0, 0, ABOUT_ICON, ABOUT_ICON);
	colors = family_part((const unsigned char *)*family, 'it32', &colors_size);
	mask = family_part((const unsigned char *)*family, 't8mk', &mask_size);
	if (colors && mask && mask_size == ABOUT_ICON * ABOUT_ICON &&
		NewGWorld(&world, 32, &bounds, NULL, NULL, 0) == noErr)
	{
		PixMapHandle map = GetGWorldPixMap(world);
		RGBColor black = { 0, 0, 0 }, white = { 0xFFFF, 0xFFFF, 0xFFFF };

		if (LockPixels(map))
		{
			picture_unpack(colors, colors_size, mask, (unsigned char *)GetPixBaseAddr(map),
				(**map).rowBytes & 0x3FFF);
			/* (CopyBits colors what it copies with the port's) */
			RGBForeColor(&black);
			RGBBackColor(&white);
			CopyBits((BitMap *)*map, &((GrafPtr)window)->portBits, &bounds, place, srcCopy, NULL);
			UnlockPixels(map);
		}
		DisposeGWorld(world);
	}
	HUnlock(family);
}

/* ---------- the About box */

static void about_line(short font, short size, short top, const char *text)
{
	TextFont(font);
	TextSize(size);
	MoveTo(ABOUT_MARGIN + ABOUT_ICON + ABOUT_MARGIN, top);
	DrawText(text, 0, (short)strlen(text));
}

const char *macos9_version(void)
{
	static char found[32];
	Handle version = GetResource('vers', 1);

	/* (after its numbers and region, the short version as a Pascal string) */
	if (!found[0] && version && GetHandleSize(version) > 7)
	{
		const unsigned char *text = (const unsigned char *)*version + 6;
		int length = text[0] < sizeof(found) - 1 ? text[0] : (int)sizeof(found) - 1;

		memcpy(found, text + 1, length);
		found[length] = 0;
	}
	return found;
}

static void about_draw(WindowPtr window)
{
	Rect place;
	char line[64];

	SetPort((GrafPtr)window);
	SetRect(&place, ABOUT_MARGIN, ABOUT_MARGIN, ABOUT_MARGIN + ABOUT_ICON, ABOUT_MARGIN + ABOUT_ICON);
	picture_draw(window, &place);
	strcpy(line, "Version ");
	strcat(line, macos9_version());
	about_line(FONT_CHARCOAL, 18, 46, "OpenCE");
	about_line(FONT_GENEVA, 10, 66, "Halo: Combat Evolved for Mac OS 9");
	about_line(FONT_GENEVA, 10, 82, line);
	about_line(FONT_GENEVA, 9, 104, "The OpenCE decompilation of the Xbox game,");
	about_line(FONT_GENEVA, 9, 116, "on the Mac by Techniix. It plays the maps");
	about_line(FONT_GENEVA, 9, 128, "of your own copy.");
	about_line(FONT_GENEVA, 9, 148, "github.com/Techniix/OpenCE_MacOS9");
}

static void about(void)
{
	Rect screen = (**GetMainDevice()).gdRect, bounds;
	WindowPtr window;
	EventRecord event;
	GrafPtr port;
	int done = 0;

	GetPort(&port);
	bounds.left = (short)((screen.right + screen.left - ABOUT_WIDTH) / 2);
	bounds.top = (short)(screen.top + (screen.bottom - screen.top - ABOUT_HEIGHT) / 3);
	bounds.right = (short)(bounds.left + ABOUT_WIDTH);
	bounds.bottom = (short)(bounds.top + ABOUT_HEIGHT);
	window = NewCWindow(NULL, &bounds, (ConstStr255Param)"\p", true, dBoxProc, (WindowPtr)-1L, false, 0);
	if (!window)
		return;
	about_draw(window);
	/* (a click or a key takes it away) */
	while (!done)
	{
		if (!WaitNextEvent(everyEvent, &event, 10, NULL))
			continue;
		if (event.what == mouseDown || event.what == keyDown)
			done = 1;
		else if (event.what == updateEvt)
		{
			BeginUpdate((WindowPtr)event.message);
			if ((WindowPtr)event.message == window)
				about_draw(window);
			EndUpdate((WindowPtr)event.message);
		}
	}
	DisposeWindow(window);
	SetPort(port);
	FlushEvents(mDownMask | mUpMask | keyDownMask, 0);
}

/* ---------- the menus */

void macos9_menu_choose(long choice)
{
	short menu = (short)(choice >> 16), item = (short)choice;
	Str255 name;

	if (menu == MENU_APPLE && item == ITEM_ABOUT)
		about();
	else if (menu == MENU_APPLE && item > ITEM_ABOUT)
	{
		GetMenuItemText(apple_menu, item, name);
		OpenDeskAcc(name);
	}
	else if (menu == MENU_FILE && item == ITEM_QUIT)
		macos9_quit_ask();
	HiliteMenu(0);
}

/* ---------- the Finder's requests */

static pascal OSErr quit_asked(const AppleEvent *event, AppleEvent *reply, long reference)
{
	(void)event;
	(void)reply;
	(void)reference;
	macos9_quit_ask();
	return noErr;
}

/* (opened with nothing, or with documents: it has none) */
static pascal OSErr nothing_to_do(const AppleEvent *event, AppleEvent *reply, long reference)
{
	(void)event;
	(void)reply;
	(void)reference;
	return noErr;
}

void macos9_apple_event(void *event)
{
	AEProcessAppleEvent(event);
}

void macos9_application_start(void)
{
	static int started;
	static const struct
	{
		unsigned long kind;
		int quits;
	} requests[] = { { 'oapp', 0 }, { 'odoc', 0 }, { 'pdoc', 0 }, { 'quit', 1 } };
	MenuHandle file_menu;
	int index;

	if (started)
		return;
	started = 1;
	apple_menu = NewMenu(MENU_APPLE, (ConstStr255Param)"\p\024");
	file_menu = NewMenu(MENU_FILE, (ConstStr255Param)"\pFile");
	if (apple_menu && file_menu)
	{
		AppendMenu(apple_menu, (ConstStr255Param)"\pAbout OpenCE Halo\311;(-");
		AppendResMenu(apple_menu, 'DRVR');
		AppendMenu(file_menu, (ConstStr255Param)"\pQuit/Q");
		InsertMenu(apple_menu, 0);
		InsertMenu(file_menu, 0);
		DrawMenuBar();
	}
	for (index = 0; index < (int)(sizeof(requests) / sizeof(requests[0])); index++)
	{
		AEInstallEventHandler('aevt', requests[index].kind, (AEEventHandlerUPP)NewRoutineDescriptor(
			(ProcPtr)(requests[index].quits ? quit_asked : nothing_to_do), HANDLER_PARAMETERS, POWERPC_CODE), 0, false);
	}
}
