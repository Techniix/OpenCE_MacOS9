/*
MACOS9_PADS.C

SDL's gamepads for Mac OS 9: what InputSprocket (part of the system since
8.5) lists as gamepads and joysticks, USB ones among them. Its functions are found when the
game runs, so that a Mac without the extension plays without pads.

InputSprocket gives a pad's elements by name ("Button 3", "Rz Axis"), after
their usages in the pad's own description, and does not say which button is
which on the pad. Two orders cover most: that of Xbox pads, and the one
that Sony's and most other makers' use. The order is told by the pad's name
or what it has; the game's own controller settings move the rest.
*/

#include <Multiverse.h>

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL3/SDL.h>

#include "retro_sdl_backend.h"

void platform_log(const char *format, ...);
void macos9_pads_pump(void);
void macos9_pads_stop(void);

/* ---------- InputSprocket (Apple Game Sprockets Guide) */

typedef struct isp_device_opaque *isp_device;
typedef struct isp_list_opaque *isp_list;
typedef struct isp_element_opaque *isp_element;

struct isp_definition
{
	Str63 name;
	OSType kind, identifier;
	UInt32 permanent, flags, permanent_more, reserved[2];
};

struct isp_information
{
	OSType label, kind;
	Str63 name;
	UInt32 reserved[2];
};

#define ISP_FUNCTIONS(X) \
	X(ISpStartup, (void)) \
	X(ISpShutdown, (void)) \
	X(ISpDevices_Extract, (UInt32 room, UInt32 *count, isp_device *devices)) \
	X(ISpDevices_Activate, (UInt32 count, isp_device *devices)) \
	X(ISpDevices_Deactivate, (UInt32 count, isp_device *devices)) \
	X(ISpDevice_GetDefinition, (isp_device device, UInt32 size, struct isp_definition *definition)) \
	X(ISpDevice_GetElementList, (isp_device device, isp_list *list)) \
	X(ISpElementList_Extract, (isp_list list, UInt32 room, UInt32 *count, isp_element *elements)) \
	X(ISpElement_GetInfo, (isp_element element, struct isp_information *information)) \
	X(ISpElement_GetSimpleState, (isp_element element, UInt32 *state))

#define X(name, parameters) static OSStatus (*p_##name) parameters;
ISP_FUNCTIONS(X)
#undef X
/* (from version 1.2 on) */
static OSStatus (*p_ISpTickle)(void);

/* ---------- the pads */

enum
{
	PAD_COUNT = 4,
	ELEMENT_COUNT = 40,
	/* how often new pads are looked for */
	LOOK_MILLISECONDS = 3000,
};

/* an element's number: buttons from 0; the axes in the usages' order */
enum { _axis_x, _axis_y, _axis_z, _axis_rx, _axis_ry, _axis_rz, AXIS_COUNT };

struct SDL_Gamepad
{
	SDL_JoystickID identifier;
	isp_device device;
	char name[64];
	bool open, xbox_order;
	int element_count, button_count;
	unsigned axes;
	struct
	{
		isp_element element;
		OSType kind;
		int number;
	} elements[ELEMENT_COUNT];
	/* as InputSprocket last gave them */
	unsigned long buttons;
	UInt32 axis[AXIS_COUNT];
	/* an axis is 0, its end, until it has moved: where it rests till then */
	unsigned heard;
	int direction;
	bool pressed[SDL_GAMEPAD_BUTTON_COUNT];
	Sint16 moved[SDL_GAMEPAD_AXIS_COUNT];
};

static struct SDL_Gamepad pads[PAD_COUNT];
static SDL_JoystickID last_identifier;
static bool sprocket_tried, sprocket_ready;

/* how many input devices the USB has (USB Manager, before Mac OS X's); 0 if it
does not say */
static int usb_pads(void)
{
	enum { NO_DEVICE = -1, HID_CLASS = 3, ANY = 0xFFFF, MOST = 64 };
	static OSStatus (*next)(SInt32 *device, ConnectionID *connection, UInt16 class, UInt16 subclass, UInt16 protocol);
	static bool tried;
	SInt32 device = NO_DEVICE;
	int count = 0;

	if (!tried)
	{
		ConnectionID library;
		SymClass symbol_class;
		Str255 error_name;
		Ptr address;

		tried = true;
		if (GetSharedLibrary((ConstStr63Param)"\pUSBManagerLib", 'pwpc', 1, &library, &address, error_name) == noErr &&
			FindSymbol(library, (unsigned char *)"\pUSBGetNextDeviceByClass", &address, &symbol_class) == noErr)
			next = (OSStatus (*)(SInt32 *, ConnectionID *, UInt16, UInt16, UInt16))address;
	}
	if (next)
	{
		ConnectionID connection = 0;

		while (count < MOST && next(&device, &connection, HID_CLASS, ANY, ANY) == noErr)
			count++;
	}
	return count;
}

static void text_of(const unsigned char *string, char *text)
{
	int length = string[0] < 63 ? string[0] : 63;

	memcpy(text, string + 1, (size_t)length);
	text[length] = 0;
}

static bool sprocket_start(void)
{
	ConnectionID library;
	SymClass symbol_class;
	Str255 error_name;
	Ptr address;
	OSStatus error;

	if (sprocket_tried)
		return sprocket_ready;
	sprocket_tried = true;
	if (GetSharedLibrary((ConstStr63Param)"\pInputSprocketLib", 'pwpc', 1, &library, &address, error_name) != noErr)
	{
		platform_log("gamepads: no InputSprocket on this Mac");
		return false;
	}
#define X(name, parameters) \
	{ \
		static const char text[] = #name; \
		Str255 pascal_name; \
		pascal_name[0] = sizeof(text) - 1; \
		memcpy(pascal_name + 1, text, sizeof(text) - 1); \
		if (FindSymbol(library, pascal_name, &address, &symbol_class) != noErr) \
		{ \
			platform_log("gamepads: InputSprocket has no " #name); \
			return false; \
		} \
		p_##name = (OSStatus (*) parameters)address; \
	}
	ISP_FUNCTIONS(X)
#undef X
	if (FindSymbol(library, (const unsigned char *)"\pISpTickle", &address, &symbol_class) == noErr)
		p_ISpTickle = (OSStatus (*)(void))address;
	error = p_ISpStartup();
	if (error != noErr)
	{
		platform_log("gamepads: InputSprocket does not start (error %ld)", (long)error);
		return false;
	}
	sprocket_ready = true;
	return true;
}

void macos9_pads_stop(void)
{
	int index;

	if (!sprocket_ready)
		return;
	sprocket_ready = false;
	for (index = 0; index < PAD_COUNT; index++)
		if (pads[index].identifier)
			p_ISpDevices_Deactivate(1, &pads[index].device);
	p_ISpShutdown();
}

/* which button or axis an element is, by its name; -1: it does not say */
static int element_number(const struct isp_information *information)
{
	static const char *const names[AXIS_COUNT] = { "X", "Y", "Z", "Rx", "Ry", "Rz" };
	char name[64];
	int length, at, index;

	text_of(information->name, name);
	length = (int)strlen(name);
	if (information->kind == 'butn')
	{
		for (at = length; at > 0 && name[at - 1] >= '0' && name[at - 1] <= '9'; at--)
			;
		return at < length ? atoi(name + at) - 1 : -1;
	}
	for (index = 0; index < AXIS_COUNT; index++)
	{
		size_t size = strlen(names[index]);

		if (!strncasecmp(name, names[index], size) && (name[size] == ' ' || name[size] == '-' || !name[size]))
			return index;
	}
	return -1;
}

static bool name_has(const char *name, const char *const *words)
{
	for (; *words; words++)
		if (strcasestr(name, *words))
			return true;
	return false;
}

static void pad_open(struct SDL_Gamepad *pad, isp_device device, const struct isp_definition *definition)
{
	static const char *const xbox_words[] = { "xbox", "x-box", "360", "xinput", "encore", NULL };
	isp_element elements[ELEMENT_COUNT];
	isp_list list;
	UInt32 count = 0;
	int index, buttons = 0, axes = 0;
	bool buttons_named = false, axes_named = false;

	memset(pad, 0, sizeof(*pad));
	pad->device = device;
	text_of(definition->name, pad->name);
	if (p_ISpDevice_GetElementList(device, &list) != noErr ||
		p_ISpElementList_Extract(list, ELEMENT_COUNT, &count, elements) != noErr)
		count = 0;
	for (index = 0; index < (int)count && index < ELEMENT_COUNT; index++)
	{
		struct isp_information information;

		memset(&information, 0, sizeof(information));
		if (p_ISpElement_GetInfo(elements[index], &information) != noErr ||
			(information.kind != 'butn' && information.kind != 'axis' && information.kind != 'dpad'))
			continue;
		pad->elements[pad->element_count].element = elements[index];
		pad->elements[pad->element_count].kind = information.kind;
		pad->elements[pad->element_count].number = element_number(&information);
		if (pad->elements[pad->element_count].number >= 0)
		{
			buttons_named |= information.kind == 'butn';
			axes_named |= information.kind == 'axis';
		}
		pad->element_count++;
	}
	/* (without numbers in their names, in the list's order) */
	for (index = 0; index < pad->element_count; index++)
	{
		if (pad->elements[index].kind == 'butn')
		{
			if (!buttons_named)
				pad->elements[index].number = buttons;
			buttons++;
		}
		else if (pad->elements[index].kind == 'axis')
		{
			if (!axes_named)
				pad->elements[index].number = axes < AXIS_COUNT ? axes : -1;
			if (pad->elements[index].number >= 0)
				pad->axes |= 1u << pad->elements[index].number;
			axes++;
		}
	}
	pad->button_count = buttons;
	/* (sixteen buttons, a hat and six axes is what EncoreOS gives every pad) */
	pad->xbox_order = name_has(pad->name, xbox_words) ||
		(buttons == 16 && pad->axes == (1u << AXIS_COUNT) - 1);
	pad->identifier = ++last_identifier;
	p_ISpDevices_Activate(1, &pad->device);
	platform_log("gamepads: \"%s\": %d buttons, axes %02x, %s order", pad->name, buttons, pad->axes,
		pad->xbox_order ? "an Xbox pad's" : "the usual");
}

static void pad_event(SDL_EventType type, SDL_JoystickID identifier)
{
	SDL_Event event;

	memset(&event, 0, sizeof(event));
	event.type = type;
	event.gdevice.timestamp = SDL_GetTicksNS();
	event.gdevice.which = identifier;
	SDL_PushEvent(&event);
}

/* pads that came, and those that went */
static void pads_look(void)
{
	isp_device devices[32];
	static UInt32 counted = (UInt32)-1;
	UInt32 count = 0, at;
	OSStatus error = p_ISpDevices_Extract(32, &count, devices);
	int index;

	if (error != noErr)
		count = 0;
	if (count > 32)
		count = 32;
	if (count != counted)
	{
		platform_log("gamepads: InputSprocket lists %lu devices (error %ld)", (unsigned long)count, (long)error);
		counted = count;
		for (at = 0; at < count; at++)
		{
			struct isp_definition definition;
			char name[64];

			memset(&definition, 0, sizeof(definition));
			error = p_ISpDevice_GetDefinition(devices[at], sizeof(definition), &definition);
			text_of(definition.name, name);
			platform_log("gamepads:   \"%s\", %.4s (error %ld)", name, (const char *)&definition.kind, (long)error);
		}
	}
	for (index = 0; index < PAD_COUNT; index++)
	{
		if (!pads[index].identifier)
			continue;
		for (at = 0; at < count && devices[at] != pads[index].device; at++)
			;
		if (at == count)
		{
			platform_log("gamepads: \"%s\" is gone", pads[index].name);
			pad_event(SDL_EVENT_GAMEPAD_REMOVED, pads[index].identifier);
			pads[index].identifier = 0;
			pads[index].open = false;
		}
	}
	for (at = 0; at < count; at++)
	{
		struct isp_definition definition;
		int free_place = -1;

		for (index = 0; index < PAD_COUNT; index++)
		{
			if (pads[index].identifier && pads[index].device == devices[at])
				break;
			if (!pads[index].identifier && free_place < 0)
				free_place = index;
		}
		if (index < PAD_COUNT || free_place < 0)
			continue;
		memset(&definition, 0, sizeof(definition));
		if (p_ISpDevice_GetDefinition(devices[at], sizeof(definition), &definition) != noErr ||
			(definition.kind != 'gmpd' && definition.kind != 'joys'))
			continue;
		pad_open(&pads[free_place], devices[at], &definition);
		pad_event(SDL_EVENT_GAMEPAD_ADDED, pads[free_place].identifier);
	}
}

/* ---------- a pad's buttons and axes as SDL has them */

static bool pad_button(const struct SDL_Gamepad *pad, SDL_GamepadButton button)
{
	/* (each order's buttons, from 0; -1 none) */
	static const signed char xbox[] = { 0, 1, 2, 3, 6, 10, 7, 8, 9, 4, 5, 11, 12, 13, 14 };
	static const signed char usual[] = { 1, 2, 0, 3, 8, 12, 9, 10, 11, 4, 5, -1, -1, -1, -1 };
	int number = button >= 0 && button < 15 ? (pad->xbox_order ? xbox : usual)[button] : -1;

	if (number >= 0 && pad->buttons >> number & 1)
		return true;
	/* (InputSprocket's directions: 1 left, then clockwise) */
	switch (button)
	{
	case SDL_GAMEPAD_BUTTON_DPAD_UP: return pad->direction >= 2 && pad->direction <= 4;
	case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return pad->direction >= 4 && pad->direction <= 6;
	case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return pad->direction >= 6 && pad->direction <= 8;
	case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return pad->direction == 1 || pad->direction == 2 || pad->direction == 8;
	default: return false;
	}
}

/* an axis that rests in its middle, down and right positive */
static Sint16 pad_stick(const struct SDL_Gamepad *pad, int axis)
{
	long value = (long)(pad->axis[axis] >> 16) - 0x8000;

	if (!(pad->heard >> axis & 1))
		return 0;
	/* (InputSprocket turns the vertical ones over) */
	if (axis == _axis_y || axis == _axis_ry)
		value = -value;
	return (Sint16)(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
}

/* one that rests at its end */
static Sint16 pad_trigger(const struct SDL_Gamepad *pad, int axis, int button)
{
	if (axis >= 0 && pad->heard >> axis & 1)
	{
		unsigned long value = pad->axis[axis] >> 17;

		return (Sint16)(axis == _axis_ry ? 32767 - value : value);
	}
	return button >= 0 && pad->buttons >> button & 1 ? 32767 : 0;
}

static Sint16 pad_axis(const struct SDL_Gamepad *pad, SDL_GamepadAxis axis)
{
	/* (the usual order's triggers are Rx and Ry where the pad has them,
	and buttons 7 and 8 in any case; an Xbox pad's right stick is Rx and Ry,
	its triggers Z and Rz) */
	bool triggers = (pad->axes & (1u << _axis_rx | 1u << _axis_ry)) == (1u << _axis_rx | 1u << _axis_ry);
	Sint16 value;

	switch (axis)
	{
	case SDL_GAMEPAD_AXIS_LEFTX: return pad_stick(pad, _axis_x);
	case SDL_GAMEPAD_AXIS_LEFTY: return pad_stick(pad, _axis_y);
	case SDL_GAMEPAD_AXIS_RIGHTX: return pad_stick(pad, pad->xbox_order ? _axis_rx : _axis_z);
	case SDL_GAMEPAD_AXIS_RIGHTY: return pad_stick(pad, pad->xbox_order ? _axis_ry : _axis_rz);
	case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
		if (pad->xbox_order)
			return pad_trigger(pad, _axis_z, -1);
		value = pad_trigger(pad, triggers ? _axis_rx : -1, 6);
		return pad->buttons >> 6 & 1 && value < 16384 ? 32767 : value;
	case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
		if (pad->xbox_order)
			return pad_trigger(pad, _axis_rz, -1);
		value = pad_trigger(pad, triggers ? _axis_ry : -1, 7);
		return pad->buttons >> 7 & 1 && value < 16384 ? 32767 : value;
	default: return 0;
	}
}

static void pad_read(struct SDL_Gamepad *pad)
{
	SDL_Event event;
	int index;

	pad->buttons = 0;
	for (index = 0; index < pad->element_count; index++)
	{
		int number = pad->elements[index].number;
		UInt32 state = 0;

		if (p_ISpElement_GetSimpleState(pad->elements[index].element, &state) != noErr)
			continue;
		if (pad->elements[index].kind == 'dpad')
			pad->direction = state <= 8 ? (int)state : 0;
		else if (pad->elements[index].kind == 'butn')
			pad->buttons |= state && number >= 0 && number < 32 ? 1ul << number : 0;
		else if (number >= 0)
		{
			pad->axis[number] = state;
			pad->heard |= state ? 1u << number : 0;
		}
	}
	for (index = 0; index < SDL_GAMEPAD_BUTTON_COUNT; index++)
	{
		bool pressed = pad_button(pad, (SDL_GamepadButton)index);

		if (pressed == pad->pressed[index])
			continue;
		pad->pressed[index] = pressed;
		memset(&event, 0, sizeof(event));
		event.type = pressed ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
		event.gbutton.timestamp = SDL_GetTicksNS();
		event.gbutton.which = pad->identifier;
		event.gbutton.button = (Uint8)index;
		event.gbutton.down = pressed;
		SDL_PushEvent(&event);
	}
	for (index = 0; index < SDL_GAMEPAD_AXIS_COUNT; index++)
	{
		Sint16 value = pad_axis(pad, (SDL_GamepadAxis)index);

		/* (a stick's trembling says nothing) */
		if (abs(value - pad->moved[index]) < 1024)
			continue;
		pad->moved[index] = value;
		memset(&event, 0, sizeof(event));
		event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
		event.gaxis.timestamp = SDL_GetTicksNS();
		event.gaxis.which = pad->identifier;
		event.gaxis.axis = (Uint8)index;
		event.gaxis.value = value;
		SDL_PushEvent(&event);
	}
}

/* with the other events */
void macos9_pads_pump(void)
{
	static Uint64 looked;
	static int usb_before = -1;
	Uint64 now = SDL_GetTicks();
	int index, usb;

	if (!sprocket_start())
		return;
	if (p_ISpTickle)
		p_ISpTickle();
	if (!looked || now - looked > LOOK_MILLISECONDS)
	{
		looked = now ? now : 1;
		pads_look();
		/* (InputSprocket lists what was there when it started: a pad
		plugged in since needs another start, a third of a second. Not
		once one is played with, and only when the USB has something new) */
		usb = usb_pads();
		if (usb_before >= 0 && usb > usb_before && !pads[0].identifier && !pads[1].identifier && !pads[2].identifier &&
			!pads[3].identifier)
		{
			platform_log("gamepads: the USB has %d input devices, %d before: InputSprocket starts again", usb,
				usb_before);
			p_ISpShutdown();
			sprocket_ready = p_ISpStartup() == noErr;
		}
		usb_before = usb;
	}
	for (index = 0; index < PAD_COUNT; index++)
		if (pads[index].identifier)
			pad_read(&pads[index]);
}

/* ---------- SDL */

static struct SDL_Gamepad *pad_of(SDL_JoystickID identifier)
{
	int index;

	for (index = 0; identifier && index < PAD_COUNT; index++)
		if (pads[index].identifier == identifier)
			return &pads[index];
	return NULL;
}

SDL_JoystickID *SDL_GetGamepads(int *count)
{
	SDL_JoystickID *list = (SDL_JoystickID *)calloc(PAD_COUNT + 1, sizeof(*list));
	int index, found = 0;

	for (index = 0; list && index < PAD_COUNT; index++)
		if (pads[index].identifier)
			list[found++] = pads[index].identifier;
	if (count)
		*count = found;
	return list;
}

SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID identifier)
{
	struct SDL_Gamepad *pad = pad_of(identifier);

	if (pad)
		pad->open = true;
	else
		SDL_SetError("no such gamepad");
	return pad;
}

void SDL_CloseGamepad(SDL_Gamepad *gamepad)
{
	if (gamepad)
		gamepad->open = false;
}

SDL_Gamepad *SDL_GetGamepadFromID(SDL_JoystickID identifier)
{
	struct SDL_Gamepad *pad = pad_of(identifier);

	return pad && pad->open ? pad : NULL;
}

SDL_JoystickID SDL_GetGamepadID(SDL_Gamepad *gamepad)
{
	return gamepad ? gamepad->identifier : 0;
}

const char *SDL_GetGamepadName(SDL_Gamepad *gamepad)
{
	return gamepad ? gamepad->name : NULL;
}

const char *SDL_GetGamepadPath(SDL_Gamepad *gamepad)
{
	(void)gamepad;
	return "InputSprocket";
}

Uint16 SDL_GetGamepadVendor(SDL_Gamepad *gamepad)
{
	(void)gamepad;
	return 0;
}

Uint16 SDL_GetGamepadProduct(SDL_Gamepad *gamepad)
{
	(void)gamepad;
	return 0;
}

SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *gamepad)
{
	static const char *const sony[] = { "dualshock", "dualsense", "playstation", "wireless controller", NULL };

	if (!gamepad)
		return SDL_GAMEPAD_TYPE_UNKNOWN;
	if (name_has(gamepad->name, sony))
		return SDL_GAMEPAD_TYPE_PS4;
	return gamepad->xbox_order ? SDL_GAMEPAD_TYPE_XBOX360 : SDL_GAMEPAD_TYPE_STANDARD;
}

bool SDL_GetGamepadButton(SDL_Gamepad *gamepad, SDL_GamepadButton button)
{
	return gamepad && button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT && gamepad->pressed[button];
}

Sint16 SDL_GetGamepadAxis(SDL_Gamepad *gamepad, SDL_GamepadAxis axis)
{
	return gamepad ? pad_axis(gamepad, axis) : 0;
}

bool SDL_RumbleGamepad(SDL_Gamepad *gamepad, Uint16 low, Uint16 high, Uint32 duration)
{
	(void)gamepad;
	(void)low;
	(void)high;
	(void)duration;
	return SDL_SetError("InputSprocket has no rumble");
}
