/*
JOBS.JS

What becomes of the maps once they are turned: discs for the Mac, one image,
or the files as they are. The page and the command line share it.
*/

import { hfsVolume, macBinary } from "./hfs.js";
import { LOBBY, MENUS, fileOf, isCustom, shareOut, title } from "./maps.js";

/* a CD's room, less what its catalog and a careful burner want */
export const CD_SIZES = { 700: 737280000 - 6e6, 650: 681984000 - 6e6 };
const MAP_TYPE = { type: "HMAP", creator: "HalO" };
const MORE = "Put these in maps", MORE_CUSTOM = "Put these in custom_maps";

const mac = text => {
	const out = new Uint8Array(text.length);
	for (let at = 0; at < text.length; at++)
		out[at] = text[at] === "\n" ? 13 : text.charCodeAt(at);
	return out;
};

function readMe(discs, custom) {
	return `Halo for Mac OS 9

1. Drag the "OpenCE Halo" folder to your hard disk. The game writes its settings and saved games beside itself, so it does not run from a CD.
${discs > 1 ? `2. From ${discs > 2 ? "each of the other CDs" : "the other CD"}, drag what is in "${MORE}" into the "maps" folder you copied${custom ? `, and what is in "${MORE_CUSTOM}" into "custom_maps"` : ""}.
3.` : "2."} Open Halo.

It needs a Power Mac with a G3 or better, Mac OS 8.6 to 9.2.2 with OpenGL, 256 MB of memory, and a graphics card with 16 MB.

Help, and newer versions: github.com/Techniix/OpenCE_MacOS9
`;
}

/* maps are { id, size, data }; game is the MacBinary of the game, or null */
export function makeVolumes(maps, { game = null, kind = "cds", cdSize = 700, name = "OpenCE Halo", date } = {}) {
	const app = game && macBinary(game);
	const first = (app ? app.data.length + app.resources.length : 0) + 1e5;
	const shared = kind === "cds" ? shareOut(maps, CD_SIZES[cdSize], first) : [{ maps }];
	const volumes = shared.map((disc, index) => {
		const files = custom => disc.maps.filter(({ id }) => isCustom(id) === custom).map(({ id, data }) => ({ name: fileOf(id), data, ...MAP_TYPE }));
		const own = files(false), others = files(true);
		const volume = shared.length > 1 ? `${name} ${index + 1}` : name;
		const items = index ? [...own.length ? [{ name: MORE, items: own }] : [], ...others.length ? [{ name: MORE_CUSTOM, items: others }] : []] :
			[{ name: "OpenCE Halo", items: [...app ? [app] : [], { name: "maps", items: own }, { name: "custom_maps", items: others }] },
				{ name: "Read Me", data: mac(readMe(shared.length, maps.some(({ id }) => isCustom(id)))), type: "TEXT", creator: "ttxt" }];
		return { name: volume, file: `${volume}.${kind === "cds" ? "iso" : "dsk"}`, maps: disc.maps, items };
	});
	return volumes.map(({ items, ...volume }) => ({ ...volume, parts: hfsVolume({ name: volume.name, items, date }) }));
}

/* how many CDs maps of these sizes take */
export const countDiscs = (maps, cdSize, gameSize) => shareOut(maps, CD_SIZES[cdSize] * 0.985, gameSize + 1e5).length;

/* what is missing for the game to work, for the maps chosen; in words, or "" */
export function whatIsMissing(ids) {
	const has = id => ids.includes(id);
	if (!has(MENUS))
		return "The game does not start without its menus (ui.map).";
	if (ids.length > 1 && !has(LOBBY))
		return `Multiplayer's lobby opens with ${title(LOBBY)} (${LOBBY}.map): without it, multiplayer does not start.`;
	return "";
}
