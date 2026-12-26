/*
FINDER.JS

What makes the discs and the download feel at home on a Mac: read-me files with
their headings, for SimpleText; the game's icon on its folder and its discs;
and where everything lies in the windows.
*/

const INITED = 0x0100, CUSTOM_ICON = 0x0400, INVISIBLE = 0x4000;
const CUSTOM_ICON_ID = -16455;
const ICON_TYPES = ["icns", "ICN#", "icl4", "icl8", "ics#", "ics4", "ics8"];

/* ---------- resources */

/* the resources of a fork: { type, id, data }; none of what is not one */
export function readResources(fork) {
	const view = new DataView(fork.buffer, fork.byteOffset, fork.byteLength), found = [];
	if (fork.length < 286 || view.getUint32(4) + view.getUint32(12) > fork.length || view.getUint32(12) < 30)
		return found;
	const datas = view.getUint32(0), map = view.getUint32(4), types = map + view.getUint16(map + 24);
	for (let index = 0; index <= view.getInt16(types); index++) {
		const at = types + 2 + index * 8, first = types + view.getUint16(at + 6);
		const type = String.fromCharCode(...fork.subarray(at, at + 4));
		for (let one = 0; one <= view.getUint16(at + 4); one++) {
			const entry = first + one * 12, start = datas + (view.getUint32(entry + 4) & 0xffffff);
			found.push({ type, id: view.getInt16(entry), data: fork.subarray(start + 4, start + 4 + view.getUint32(start)) });
		}
	}
	return found;
}

/* a fork with these, none of them with a name */
export function makeResources(resources) {
	const types = [...new Set(resources.map(({ type }) => type))];
	const size = resources.reduce((total, { data }) => total + 4 + data.length, 0);
	const mapSize = 28 + 2 + types.length * 8 + resources.length * 12;
	const out = new Uint8Array(256 + size + mapSize), view = new DataView(out.buffer);
	[256, 256 + size, size, mapSize].forEach((value, index) => {
		view.setUint32(index * 4, value);
		view.setUint32(256 + size + index * 4, value);
	});
	let at = 256;
	const map = at + size, starts = new Map();
	for (const resource of resources) {
		starts.set(resource, at - 256);
		view.setUint32(at, resource.data.length);
		out.set(resource.data, at + 4);
		at += 4 + resource.data.length;
	}
	view.setUint16(map + 24, 28);
	view.setUint16(map + 26, mapSize);
	view.setInt16(map + 28, types.length - 1);
	let list = 2 + types.length * 8;
	types.forEach((type, index) => {
		const own = resources.filter(resource => resource.type === type), entry = map + 30 + index * 8;
		for (let letter = 0; letter < 4; letter++)
			out[entry + letter] = type.charCodeAt(letter);
		view.setUint16(entry + 4, own.length - 1);
		view.setUint16(entry + 6, list);
		for (const resource of own) {
			view.setInt16(map + 28 + list, resource.id);
			view.setInt16(map + 28 + list + 2, -1);
			view.setUint32(map + 28 + list + 4, starts.get(resource));
			list += 12;
		}
	});
	return out;
}

/* ---------- texts */

const HEADING = [14, 1], TEXT = [12, 0]; /* (size, bold) */
const GENEVA = 3;

/* a read-me for SimpleText: a line that begins with # is a heading, one with
- an item of a list */
export function readMeFile(name, text) {
	const runs = [], bytes = [];
	for (const line of text.trim().split("\n")) {
		const heading = line.startsWith("# "), shown = heading ? line.slice(2) : line.replace(/^- /, "\u2022 ");
		const style = heading ? HEADING : TEXT;
		if (!runs.length || runs[runs.length - 1].style !== style)
			runs.push({ at: bytes.length, style });
		for (const letter of shown)
			bytes.push(letter === "\u2022" ? 0xa5 : letter.charCodeAt(0));
		bytes.push(13);
	}
	if (bytes.length > 32000 || bytes.some(byte => byte > 0xa5))
		throw new Error(`"${name}" is not for SimpleText`);
	/* (the scrap of the Text Edit manager: where each style begins, its line's
	height and ascent, its font, face, size and color) */
	const styles = new DataView(new ArrayBuffer(2 + runs.length * 20));
	styles.setInt16(0, runs.length);
	runs.forEach(({ at, style: [size, face] }, index) => {
		const entry = 2 + index * 20;
		styles.setInt32(entry, at);
		styles.setInt16(entry + 4, size + 4);
		styles.setInt16(entry + 6, size);
		styles.setInt16(entry + 8, GENEVA);
		styles.setUint8(entry + 10, face);
		styles.setInt16(entry + 12, size);
	});
	/* ('ttro': to read, not to change) */
	return { name, data: Uint8Array.from(bytes), type: "ttro", creator: "ttxt",
		resources: makeResources([{ type: "styl", id: 128, data: new Uint8Array(styles.buffer) }]) };
}

export const INSTALL = discs => `# Halo for Mac OS 9

# To install
Drag the OpenCE Halo folder to your hard disk. The game writes its settings and saved games beside itself, so it does not run from a CD.
${discs > 1 ? `
From ${discs > 2 ? "each of the other CDs" : "the other CD"}, drag what is in "Put these in maps" into the maps folder you copied, and what is in "Put these in custom_maps", if there is one, into custom_maps.
` : ""}
Then open Halo in that folder. The Read Me beside it has the keys, the settings and what to do when something is wrong.
`;

export const GUIDE = `# Halo for Mac OS 9
This is a test version of OpenCE, Halo: Combat Evolved from its own code, for Mac OS 9. It has run in an emulator and on no real Mac yet: yours may be the first. Please tell how it went, also when it did not start.

# What it needs
- A Power Macintosh with a G3 or G4
- Mac OS 9.0 to 9.2.2, with OpenGL 1.2 or later (Mac OS 9.1 and later have it)
- 256 MB of memory, or virtual memory turned on in the Memory control panel
- A 3D card with 16 MB of video memory
- 350 MB free on the hard disk, beside the maps

# The maps
The game's levels are not included. They come from your own disc of the Xbox game: on a newer computer, open "Halo Disc to Mac.html" in a browser. It makes CDs with the game and its maps for this Mac, or the maps alone. Those go in the maps folder beside Halo, and Custom Edition's in custom_maps.

# Starting
Quit other programs, then open Halo. The first start takes longer, and so does the first start of each level.

# Keys
- Move: W A S D. Look: the mouse. Jump: Space. Crouch: Control or C
- Fire: the mouse button. Grenade: G. Melee: F. Reload: R. Zoom: Z
- Switch weapon: 1. Switch grenade: X. Pick up, enter, open: E
- Flashlight: Q. Pause: Escape. Quit: Command-Q
A USB gamepad works too. In the menus: the arrow keys, Return and Escape, or the mouse.

# Settings
Most are in the game's menus. The others are in config.toml, which Halo writes beside itself. Open it with SimpleText while the game is not running:
- old_card_detail: "auto", or "full", "reduced" or "low". Low is the fastest
- resolution: "640x480", or "800x600" and "1024x768", which are slower
- texture_memory: try 8 if textures make it stutter
- show_fps: true shows frames a second
Put config.toml in the Trash to begin again.

# The benchmark
Open Halo Benchmark. Halo then measures this Mac and plays a few scenes by itself, in 5 to 20 minutes. Leave the Mac alone until it says it is done. It writes "Halo Report.txt" in this folder: the Mac's model, system and graphics card, times, and small pictures of the scenes. Nothing is sent anywhere by itself. Without maps it measures the Mac and its card alone, which helps too.
If the Mac stops or crashes meanwhile, open Halo Benchmark again: it goes on after the place where it stopped.

# When something is wrong
- Halo says there is no OpenGL or no 3D card: look for their extensions in the Extensions Manager.
- It is slow: set old_card_detail to "low", and quit other programs.
- It does not start, or its colors are wrong: open OpenGL Probe, if it is in this folder. It writes "OpenGL Probe.txt", which says what the card can do.

# Tell how it went
On any computer: github.com/Techniix/OpenCE_MacOS9/issues
The most useful is "Halo Report.txt", which Halo Benchmark makes. It has what is needed to make the game faster on Macs like yours. Say in a few words how the game played.
If the benchmark does not run, send the Mac's model, its graphics card and Mac OS version, what happened, and "Halo Log.txt" and "debug.txt" from this folder. Copy those two before the next start, which begins them anew. Do not send maps.

OpenCE is free software (GNU AGPL 3). It is not made or endorsed by Microsoft, Bungie or Halo Studios.
`;

/* ---------- windows */

/* the game's icon for the folder or the disc that this file is in */
function iconFile(app) {
	const icons = readResources(app.resources).filter(({ type, id }) => id === 128 && ICON_TYPES.includes(type));
	return { name: "Icon\r", type: "\0\0\0\0", creator: "MACS", flags: INVISIBLE, data: new Uint8Array(0),
		resources: makeResources(icons.map(icon => ({ ...icon, id: CUSTOM_ICON_ID }))) };
}

const place = (item, across, down) => ({ ...item, flags: (item.flags || 0) | INITED, place: [across, down] });
/* (its corners on the screen: a 640 by 480 one has room for it) */
const opened = (folder, width, height) => ({ ...folder, window: [60, 40, 60 + height, 40 + width] });
const withIcon = (folder, app) => app && readResources(app.resources).some(({ id }) => id === 128) ? { ...folder, flags: (folder.flags || 0) | CUSTOM_ICON, items: [...folder.items, iconFile(app)] } : folder;

/* opened, it starts the game to measure this Mac (port/macos9/src/benchmark.c,
which looks at the type) */
const BENCHMARK = { name: "Halo Benchmark", type: "HBCH", creator: "HalO",
	data: Uint8Array.from("Open this to measure how Halo runs on this Mac.\r", letter => letter.charCodeAt(0)) };

/* the folder a player copies: the game, its read-me, its maps and what else
there is */
export function gameFolder({ app, maps = [], customMaps = [], others = [] }) {
	const items = [...app ? [place(app, 48, 20), place(BENCHMARK, 268, 20)] : [], place(readMeFile("Read Me", GUIDE), 48, 100),
		place({ name: "maps", items: maps }, 158, 20), place({ name: "custom_maps", items: customMaps }, 158, 100),
		...others.map((item, index) => place(item, 268, 100 + index * 80))];
	return withIcon(opened({ name: "OpenCE Halo", items }, 350, 190), app);
}

/* a disc whose window opens by itself, with what to drag and how */
export const laidOut = (name, items, app) =>
	withIcon(opened({ name, items: items.map((item, index) => place(item, 60 + index % 3 * 130, 40)) }, items.length > 2 ? 420 : 300, 140), app);
