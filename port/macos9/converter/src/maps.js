/*
MAPS.JS

The Xbox disc's maps, as the game names them, and how they go onto discs.
*/

export const CAMPAIGN = [
	["a10", "The Pillar of Autumn"], ["a30", "Halo"], ["a50", "The Truth and Reconciliation"],
	["b30", "The Silent Cartographer"], ["b40", "Assault on the Control Room"], ["c10", "343 Guilty Spark"],
	["c20", "The Library"], ["c40", "Two Betrayals"], ["d20", "Keyes"], ["d40", "The Maw"],
];
export const MULTIPLAYER = [
	["beavercreek", "Battle Creek"], ["sidewinder", "Sidewinder"], ["damnation", "Damnation"], ["ratrace", "Rat Race"],
	["prisoner", "Prisoner"], ["hangemhigh", "Hang 'Em High"], ["chillout", "Chill Out"], ["carousel", "Derelict"],
	["boardingaction", "Boarding Action"], ["bloodgulch", "Blood Gulch"], ["wizard", "Wizard"],
	["putput", "Chiron TL-34"], ["longest", "Longest"],
];
/* the menus, which the game does not start without */
export const MENUS = "ui";
/* the map the game's lobby opens with, whichever is played */
export const LOBBY = "carousel";

const names = new Map([...CAMPAIGN, ...MULTIPLAYER, [MENUS, "Menus"]]);
const order = new Map([MENUS, ...MULTIPLAYER.map(([id]) => id), ...CAMPAIGN.map(([id]) => id)].map((id, at) => [id, at]));

export const title = id => isCustom(id) ? customTitle(id) : names.get(id) || id;
export const byOrder = (a, b) => (order.get(a.id) ?? 99) - (order.get(b.id) ?? 99) || (a.id < b.id ? -1 : 1);

/* Custom Edition's maps are kept apart from the disc's of the same name. A
Mac's file has 31 letters for its name: these have less, and .map */
const CUSTOM = "custom:";
export const RESOURCE_MAPS = ["bitmaps", "sounds", "loc"];
export const customId = name => CUSTOM + name;
export const isCustom = id => id.startsWith(CUSTOM);
export const fileOf = id => `${isCustom(id) ? id.slice(CUSTOM.length, CUSTOM.length + 27) : id}.map`;
export const tooLong = id => isCustom(id) && id.length > CUSTOM.length + 27;
/* (as the game's menus show it) */
export const customTitle = id => id.slice(CUSTOM.length).replace(/[_]+/g, " ").replace(/(^| )([a-z])/g, (all, before, letter) => before + letter.toUpperCase());

/* a map's identifier, from its file's name */
export const idOf = path => path.split(/[/\\]/).pop().replace(/\.map$/i, "").toLowerCase();

/* the maps shared out over discs: the menus and the multiplayer maps first,
then each campaign map on the first disc with room. sizes are the converted
files'; first is what else the first disc holds */
export function shareOut(maps, capacity, first) {
	const discs = [{ used: first, maps: [] }];

	for (const map of [...maps].sort(byOrder)) {
		let disc = discs.find(candidate => candidate.used + map.size <= capacity);
		if (!disc)
			discs.push(disc = { used: 0, maps: [] });
		disc.maps.push(map);
		disc.used += map.size;
	}
	return discs;
}
