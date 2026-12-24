/*
PAGE.JS

The converter's page: a disc in, CDs out.
*/

import { inspect } from "./convert.js";
import { resourcesNamed } from "./custom_edition.js";
import { findDisc, listDisc } from "./disc.js";
import { countDiscs, makeVolumes, whatIsMissing } from "./jobs.js";
import { CAMPAIGN, MENUS, MULTIPLAYER, RESOURCE_MAPS, byOrder, customId, fileOf, idOf, isCustom, title, tooLong } from "./maps.js";

const at = id => document.getElementById(id);
const SVG = "http://www.w3.org/2000/svg";
const megabytes = size => `${Math.round(size / 1e6).toLocaleString()}\u00a0MB`;
const counted = (count, one, many = `${one}s`) => `${count} ${count === 1 ? one : many}`;

function element(name, attributes = {}, ...children) {
	const made = document.createElement(name);
	for (const [key, value] of Object.entries(attributes)) {
		if (key in made)
			made[key] = value;
		else
			made.setAttribute(key, value);
	}
	made.append(...children);
	return made;
}

/* the maps: { id, title, file, size, chosen, arc, state, done, data } */
let maps = [], resources = {}, sourceName = "", workers = [], stopped = false, volumes = [];
let game = null;

const stage = name => { at("app").dataset.stage = name; };
const chosen = () => maps.filter(map => map.chosen);

/* ---------- the disc */

/* a piece of a ring, from one share of the turn to another */
function ring(from, to, radius) {
	const point = share => [Math.sin(share * 2 * Math.PI) * radius, -Math.cos(share * 2 * Math.PI) * radius].map(value => value.toFixed(2)).join(" ");
	return `M${point(from)}A${radius} ${radius} 0 ${to - from > .5 ? 1 : 0} 1 ${point(to)}`;
}

function arcs(holder, pieces, radius, gap) {
	const total = pieces.reduce((sum, piece) => sum + piece.size, 0) || 1;
	let place = 0;

	holder.replaceChildren();
	return pieces.map(piece => {
		const share = piece.size / total, group = document.createElementNS(SVG, "g");
		const room = Math.min(gap, share * .3), way = ring(place + room / 2, place + share - room / 2, radius);
		group.setAttribute("class", "arc on");
		for (const name of ["arc-under", "arc-over"]) {
			const path = document.createElementNS(SVG, "path");
			path.setAttribute("class", name);
			path.setAttribute("d", way);
			if (name === "arc-over") {
				path.setAttribute("pathLength", "1");
				path.setAttribute("stroke-dasharray", "1 2");
				path.style.strokeDashoffset = "1.01";
			}
			group.append(path);
		}
		holder.append(group);
		place += share;
		return group;
	});
}

const filled = (arc, share) => { arc.lastChild.style.strokeDashoffset = share ? 1 - share : 1.01; };

function hub(main, note) {
	at("hub-main").textContent = main;
	at("hub-note").textContent = note;
}

function blankDisc() {
	arcs(at("arcs"), Array.from({ length: 24 }, (_, index) => ({ size: 3 + index * 7 % 5 })), 159, .005);
	at("arcs").setAttribute("class", "blank");
	hub("Drop", "a disc image or a maps folder here");
	at("source-name").textContent = "";
}

/* ---------- opening */

/* adding: to the maps there are already */
async function openFiles(files, name, adding = false) {
	const problem = at(adding ? "add-problem" : "empty-problem"), found = new Map(), given = {};

	problem.textContent = "";
	if (!adding)
		hub("…", "reading");
	try {
		if (!files.length)
			throw new Error("There is nothing in it to read.");
		for (const file of files) {
			if (/\.map$/i.test(file.name)) {
				const id = idOf(file.name), first = new Uint8Array(await file.slice(0, 0x800).arrayBuffer());
				/* (Custom Edition's shared files, by their names and first byte) */
				if (RESOURCE_MAPS.includes(id) && first[0] === RESOURCE_MAPS.indexOf(id) + 1 && !first[1])
					given[id] = file;
				else
					found.set(inspect(first).kind === "custom" || inspect(first).custom ?
						customId(file.name.replace(/\.map$/i, "")) : id, file);
				continue;
			}
			if (files.length > 1 && !/\.(iso|xiso|img)$/i.test(file.name))
				continue;
			const source = { size: file.size,
				read: async (offset, length) => new Uint8Array(await file.slice(offset, offset + length).arrayBuffer()) };
			const start = await findDisc(source);
			if (start < 0) {
				if (files.length > 1)
					continue;
				throw new Error(`${file.name} is not an image of an Xbox disc. If it is a zip or a rar, unpack it first.`);
			}
			for (const entry of await listDisc(source, start))
				if (/(^|\/)maps\/[^/]+\.map$/i.test(entry.path))
					found.set(idOf(entry.path), file.slice(entry.offset, entry.offset + entry.size));
			if (!found.size)
				throw new Error("That is an Xbox disc, but not Halo's: it has no maps folder.");
		}
		if (!found.size && !(adding && Object.keys(given).length))
			throw new Error("There are no .map files there. Choose the maps folder itself, or an image of the disc.");
		if (!adding)
			resources = {};
		Object.assign(resources, given);
		const opened = [], refused = [];
		for (const [id, file] of found) {
			const about = inspect(new Uint8Array(await file.slice(0, 0x800).arrayBuffer()));
			if (about.kind === "xbox" || about.kind === "converted" || about.kind === "custom")
				opened.push({ id, title: title(id), file, size: file.size, chosen: true, already: about.kind === "converted",
					needs: about.kind === "custom" ? await resourcesNamed(async (offset, length) =>
						new Uint8Array(await file.slice(offset, offset + length).arrayBuffer())) : [] });
			else
				refused.push(about.kind);
		}
		if (!opened.length && refused.length) {
			throw new Error(refused.includes("pc") ?
				"Those are the maps of Halo for the PC. This needs the ones from the Xbox disc, or Custom Edition's." :
				"Those .map files are not from Halo on the Xbox or Custom Edition.");
		}
		if (adding)
			opened.push(...maps.filter(map => !opened.some(other => other.id === map.id)));
		else
			sourceName = name;
		maps = opened.sort(byOrder);
		if (maps.every(map => isCustom(map.id)))
			document.querySelector("input[name=kind][value=maps]").checked = true;
		showReady();
	} catch (error) {
		problem.textContent = error.message;
		if (adding)
			return;
		blankDisc();
		stage("empty");
	}
}

/* Custom Edition's files a map needs that have not been given */
const lacks = map => (map.needs || []).filter(name => !resources[name]).map(name => `${name}.map`);

async function dropped(items) {
	const files = [], entries = [...items].map(item => item.webkitGetAsEntry && item.webkitGetAsEntry()).filter(Boolean);
	const walk = async entry => {
		if (entry.isFile) {
			files.push(await new Promise((done, failed) => entry.file(done, failed)));
			return;
		}
		const reader = entry.createReader();
		for (;;) {
			const some = await new Promise((done, failed) => reader.readEntries(done, failed));
			if (!some.length)
				break;
			for (const child of some)
				await walk(child);
		}
	};
	for (const entry of entries)
		await walk(entry);
	openFiles(files, entries.length === 1 ? entries[0].name : counted(files.length, "file"), at("app").dataset.stage === "ready");
}

/* ---------- choosing */

function mapList(name, members) {
	const all = element("input", { type: "checkbox" });
	const rows = members.map(map => {
		const missing = lacks(map), box = element("input", { type: "checkbox", checked: map.chosen, disabled: missing.length > 0 });
		box.addEventListener("change", () => { map.chosen = box.checked; update(); });
		const row = element("li", {}, element("label", {}, box, element("span", {}, map.title), element("small", {}, missing.length ? `needs ${missing.join(", ")}` : megabytes(map.size))));
		row.addEventListener("pointerenter", () => map.arc.classList.add("shown"));
		row.addEventListener("pointerleave", () => map.arc.classList.remove("shown"));
		map.box = box;
		return row;
	});
	const update = () => {
		const count = members.filter(map => map.chosen).length;
		all.checked = count === members.length;
		all.indeterminate = count > 0 && count < members.length;
		showChoice();
	};
	all.addEventListener("change", () => {
		for (const map of members)
			map.box.checked = map.chosen = all.checked && !map.box.disabled;
		update();
	});
	const count = members.filter(map => map.chosen).length;
	all.checked = count === members.length;
	all.indeterminate = count > 0 && count < members.length;
	return element("div", { className: "list" }, element("h3", {}, element("label", {}, all, name)), element("ul", {}, ...rows));
}

function showReady() {
	const campaign = new Set(CAMPAIGN.map(([id]) => id)), multiplayer = new Set(MULTIPLAYER.map(([id]) => id));
	const lists = [["Campaign", maps.filter(map => campaign.has(map.id))], ["Multiplayer", maps.filter(map => multiplayer.has(map.id))],
		["Custom Edition", maps.filter(map => isCustom(map.id))],
		["Other maps", maps.filter(map => !campaign.has(map.id) && !multiplayer.has(map.id) && !isCustom(map.id) && map.id !== MENUS)]];
	for (const map of maps) {
		const missing = lacks(map).length > 0;
		if (missing || map.waited)
			map.chosen = !missing;
		map.waited = missing;
	}
	const pieces = arcs(at("arcs"), maps, 159, .005);

	at("arcs").removeAttribute("class");
	maps.forEach((map, index) => { map.arc = pieces[index]; map.state = ""; map.data = null; });
	at("source-name").textContent = sourceName;
	const count = maps.filter(map => map.id !== MENUS).length;
	at("ready-title").textContent = count ? `${counted(count, "map")} to put on your Mac` : "Only the menus are there";
	at("lists").replaceChildren(...lists.filter(([, members]) => members.length).map(list => mapList(...list)));
	stage("ready");
	showChoice();
}

const kind = () => document.querySelector("input[name=kind]:checked").value;
const withGame = () => game && at("with-game").checked && kind() !== "maps";

function showChoice() {
	const some = chosen(), what = kind(), size = some.reduce((sum, map) => sum + map.size, 0);
	const discs = countDiscs(some, at("cd-size").value, game && at("with-game").checked ? game.length : 0);
	const others = some.filter(map => map.id !== MENUS).length;

	for (const map of maps) {
		map.arc.classList.toggle("on", map.chosen);
		map.arc.classList.toggle("bad", map.state === "bad");
		filled(map.arc, 0);
	}
	hub(megabytes(size), some.length ? `in ${counted(some.length, "file")}` : "nothing chosen");
	at("cds-name").textContent = some.length ? counted(discs, "CD") : "CDs";
	at("start").textContent = what === "cds" ? `Make ${counted(discs, "CD")}` : what === "image" ? "Make the disk image" : `Convert ${counted(some.length, "map")}`;
	at("start").disabled = !others;
	const missing = [...new Set(maps.flatMap(lacks))], long = some.filter(map => tooLong(map.id));
	at("caution").textContent = missing.length ?
		`Some custom maps use files that come with Halo Custom Edition: ${missing.join(", ")}. They are in its maps folder. Add them with the button below.` :
		long.length ? `${long.map(map => map.title).join(", ")}: a Mac's file names are shorter. It plays, but not in network games with other computers.` :
		others && what !== "maps" ? whatIsMissing(some.map(map => map.id)) : "";
	at("cd-size").disabled = what !== "cds";
	at("volume-name").disabled = what === "maps";
	at("with-game").disabled = what === "maps";
	at("command").textContent = ["node cli.mjs", JSON.stringify(sourceName || "halo.iso"), "-o out",
		...what === "maps" ? ["--maps"] : what === "image" ? ["--image"] : at("cd-size").value === "650" ? ["--cd-size 650"] : [],
		...some.length < maps.length ? [`--only ${some.filter(map => !isCustom(map.id)).map(map => map.id).join(",")}`] : [],
		...some.some(map => isCustom(map.id)) ? ["--custom maps/"] : [],
		...at("texture-size").value === "512" ? [] : [`--texture-size ${at("texture-size").value}`],
		...at("packed").checked ? [] : ["--unpacked"],
		...what !== "maps" && at("volume-name").value !== "OpenCE Halo" ? [`--name ${JSON.stringify(at("volume-name").value)}`] : [],
		...withGame() ? ["--game Halo.bin"] : []].join(" ");
}

/* ---------- making */

const SHARES = { read: .05, unpack: .12, turn: .3, pack: .62 };

function progress() {
	const some = chosen(), total = some.reduce((sum, map) => sum + map.size, 0);
	const made = some.reduce((sum, map) => sum + map.size * (map.share || 0), 0);
	hub(`${Math.floor(made / total * 100)}%`, `${some.filter(map => map.share === 1).length} of ${some.length}`);
	at("busy-note").textContent = some.filter(map => map.share && map.share < 1).map(map => map.title).join(", ") || "Putting it together";
}

function turnAll(some) {
	return new Promise((done, failed) => {
		const queue = [...some].sort((a, b) => b.size - a.size), source = URL.createObjectURL(new Blob([WORKER], { type: "text/javascript" }));
		let left = queue.length;
		const next = worker => {
			const map = queue.shift();
			worker.map = map;
			if (map)
				worker.postMessage({ job: map.id, file: map.file, packed: at("packed").checked,
					custom: isCustom(map.id) && !map.already ? { ...resources, side: Number(at("texture-size").value) } : null });
		};
		workers = Array.from({ length: Math.min(Number(at("threads").value), left) }, () => {
			const worker = new Worker(source);
			worker.onmessage = ({ data }) => {
				const map = worker.map;
				if (data.step) {
					map.share = data.step === "custom" ? .05 + data.part * .9 : SHARES[data.step];
				} else if (data.error && isCustom(map.id)) {
					/* (anyone's map: the others are made without it) */
					map.state = "bad";
					map.arc.classList.add("bad");
					map.share = 1;
					map.why = data.error.replace(/\.$/, "");
					left--;
				} else if (data.error) {
					map.state = "bad";
					map.arc.classList.add("bad");
					failed(new Error(`${map.title} (${map.id}.map) could not be converted: ${data.error.replace(/\.$/, "")}.`));
					return;
				} else {
					map.share = 1;
					map.data = data.data;
					map.notes = data.done.notes || [];
					left--;
				}
				filled(map.arc, map.share);
				progress();
				if (!left)
					done();
				else if (!data.step)
					next(worker);
			};
			worker.onerror = event => failed(new Error(`${worker.map.title} could not be converted: ${event.message || "the browser ran out of memory"}. Try fewer maps at a time, under Advanced.`));
			next(worker);
			return worker;
		});
	});
}

function stopWorkers() {
	for (const worker of workers)
		worker.terminate();
	workers = [];
}

async function start() {
	const some = chosen(), what = kind();

	stopped = false;
	for (const map of maps) {
		map.share = 0;
		map.state = "";
		map.data = null;
		map.why = "";
		map.arc.classList.remove("bad");
	}
	at("busy-title").textContent = `Turning ${counted(some.length, "map")} around`;
	stage("busy");
	progress();
	window.scrollTo({ top: 0 });
	at("done-problem").textContent = "";
	try {
		await turnAll(some);
		const made = some.filter(map => map.data).map(({ id, title: name, data }) => ({ id, title: name, data, size: data.size }));
		if (!made.length)
			throw new Error(some.map(map => `${map.title}: ${map.why}.`).join(" "));
		volumes = what === "maps" ? made.map(map => ({ name: map.title, file: fileOf(map.id), maps: [map], parts: [map.data], loose: true })) :
			makeVolumes(made, { game: withGame() ? game : null, kind: what, cdSize: at("cd-size").value,
				name: at("volume-name").value.trim() || "OpenCE Halo" });
		showDone(what);
		showNotes(some);
	} catch (error) {
		if (stopped)
			return;
		showReady();
		at("caution").textContent = error.message;
	} finally {
		stopWorkers();
	}
}

/* ---------- giving */

async function save(volume, button) {
	const blob = new Blob(volume.parts, { type: "application/octet-stream" });

	if (window.showSaveFilePicker) {
		try {
			const handle = await showSaveFilePicker({ suggestedName: volume.file });
			button.textContent = "Saving…";
			button.disabled = true;
			await blob.stream().pipeTo(await handle.createWritable());
			button.textContent = "Saved";
		} catch (error) {
			button.textContent = "Save";
			if (error.name !== "AbortError")
				at("done-problem").textContent = `It was not saved: ${error.message}`;
		}
		button.disabled = false;
		return;
	}
	const link = element("a", { href: URL.createObjectURL(blob), download: volume.file });
	link.click();
	setTimeout(() => URL.revokeObjectURL(link.href), 600000);
	button.textContent = "Save again";
}

async function saveMaps(button) {
	if (!window.showDirectoryPicker) {
		for (const volume of volumes) {
			save(volume, element("button"));
			await new Promise(done => setTimeout(done, 400));
		}
		return;
	}
	try {
		const folder = await showDirectoryPicker({ mode: "readwrite" });
		button.disabled = true;
		for (const [index, volume] of volumes.entries()) {
			button.textContent = `Saving ${index + 1} of ${volumes.length}`;
			const handle = await folder.getFileHandle(volume.file, { create: true });
			await volume.parts[0].stream().pipeTo(await handle.createWritable());
		}
		button.textContent = "Saved";
	} catch (error) {
		button.textContent = "Save to a folder";
		if (error.name !== "AbortError")
			at("done-problem").textContent = `They were not saved: ${error.message}`;
	}
	button.disabled = false;
}

function result(name, note, pieces, label, act) {
	const picture = document.createElementNS(SVG, "svg"), button = element("button", { className: "main", type: "button" }, label);
	picture.setAttribute("viewBox", "-200 -200 400 400");
	picture.setAttribute("aria-hidden", "true");
	const face = document.createElementNS(SVG, "circle"), holder = document.createElementNS(SVG, "g");
	face.setAttribute("r", "192");
	face.setAttribute("fill", "#fff");
	face.setAttribute("stroke", "#7fa3aa");
	face.setAttribute("stroke-width", "4");
	picture.append(face, holder);
	for (const arc of arcs(holder, pieces, 122, .012))
		for (const path of arc.children)
			path.setAttribute("style", `fill:none;stroke-width:92;stroke:${path.className.baseVal === "arc-over" ? "none" : "var(--visor)"}`);
	button.addEventListener("click", () => act(button));
	return element("li", {}, picture, element("div", {}, element("b", {}, name), element("p", {}, note)), button);
}

function showDone(what) {
	const size = volume => volume.parts.reduce((sum, part) => sum + (part.size ?? part.length), 0);
	const listed = members => members.filter(map => map.id !== MENUS).map(map => map.title);
	const short = members => {
		const names = listed(members), all = names.length;
		return all > 4 ? `${names.slice(0, 3).join(", ")} and ${all - 3} more` : names.join(", ");
	};

	hub("Done", megabytes(volumes.reduce((sum, volume) => sum + size(volume), 0)));
	if (what === "maps") {
		at("done-title").textContent = `${counted(volumes.length, "map")} ready`;
		at("results").replaceChildren(result("maps", short(volumes.map(volume => volume.maps[0])), volumes.map(volume => ({ size: size(volume) })),
			"Save to a folder", saveMaps));
	} else {
		at("done-title").textContent = what === "cds" ? `${counted(volumes.length, "CD")} ready to burn` : "Your disk image is ready";
		at("results").replaceChildren(...volumes.map((volume, index) => result(volume.name,
			`${index === 0 && withGame() ? "The game, " : ""}${short(volume.maps)}. ${megabytes(size(volume))}`, volume.maps, "Save", button => save(volume, button))));
	}
	const steps = what === "maps" ? [
		...volumes.some(volume => !isCustom(volume.maps[0].id)) ? ["Copy the files into the maps folder beside Halo on your Mac."] : [],
		...volumes.some(volume => isCustom(volume.maps[0].id)) ? ["Copy the custom maps into a folder named custom_maps beside Halo."] : [], "Open Halo."] : what === "cds" ? [
		`Save ${volumes.length > 1 ? "each image" : "the image"}, then burn it as an image: "Burn disc image" on Windows, "Burn" in the Finder's menu on a newer Mac. Copying the file onto a blank disc does not work.`,
		"On the Mac, drag the OpenCE Halo folder from the CD to the hard disk.",
		...volumes.length > 1 ? [`From ${volumes.length > 2 ? "the other CDs" : "the second CD"}, drag the maps into the maps folder you copied.`] : [],
		"Open Halo.",
	] : ["Save the image, and write it to the disk or give it to the emulator as a hard disk or a CD.",
		"On the Mac, drag the OpenCE Halo folder to the hard disk.", "Open Halo."];
	if (what !== "maps" && !withGame())
		steps.splice(steps.length - 1, 0, "Put the game itself in the OpenCE Halo folder: it is not on the disc.");
	at("steps").replaceChildren(...steps.map(step => element("li", {}, step)));
	stage("done");
}

/* what could not be made of the custom maps, or not all of it */
function showNotes(some) {
	const lines = some.filter(map => map.why).map(map => `${map.title} was left out: ${map.why}.`);
	for (const map of some)
		if (map.data && map.notes && map.notes.length)
			lines.push(`${map.title}: ${map.notes[0]}${map.notes.length > 1 ? ` (and ${map.notes.length - 1} more like it)` : ""}`);
	at("done-problem").replaceChildren(...lines.map(line => element("span", {}, line)));
}

/* ---------- the page */

function wire() {
	const threads = Math.max(1, Math.min(3, (navigator.hardwareConcurrency || 2) - 1, Math.floor((navigator.deviceMemory || 8) / 2)));
	at("threads").append(...[1, 2, 3, 4, 6, 8].map(count => element("option", { value: count, selected: count === threads }, String(count))));
	at("pick-image").addEventListener("click", () => at("image-input").click());
	at("pick-folder").addEventListener("click", () => at("folder-input").click());
	at("another").addEventListener("click", () => { blankDisc(); stage("empty"); });
	at("again").addEventListener("click", showReady);
	at("start").addEventListener("click", start);
	at("cancel").addEventListener("click", () => { stopped = true; stopWorkers(); showReady(); });
	at("add-custom").addEventListener("click", () => at("custom-input").click());
	for (const id of ["image-input", "folder-input", "custom-input"]) {
		at(id).addEventListener("change", ({ target }) => {
			const files = [...target.files];
			if (files.length)
				openFiles(files, id === "folder-input" ? files[0].webkitRelativePath.split("/")[0] : files.length === 1 ? files[0].name : counted(files.length, "file"), id === "custom-input");
			target.value = "";
		});
	}
	for (const id of ["kinds", "cd-size", "packed", "texture-size", "with-game", "volume-name"])
		at(id).addEventListener("input", showChoice);
	addEventListener("dragover", event => { event.preventDefault(); document.body.classList.add("dropping"); });
	addEventListener("dragleave", event => { if (!event.relatedTarget) document.body.classList.remove("dropping"); });
	addEventListener("drop", event => {
		event.preventDefault();
		document.body.classList.remove("dropping");
		if (at("app").dataset.stage !== "busy")
			dropped(event.dataTransfer.items);
	});
	blankDisc();
	if (typeof CompressionStream === "undefined" || typeof DecompressionStream === "undefined") {
		at("empty-problem").textContent = "This browser is too old for it. Use a current Chrome, Edge, Firefox or Safari.";
		at("pick-image").disabled = at("pick-folder").disabled = true;
	}
	at("with-game-row").hidden = !GAME;
	if (GAME) {
		fetch(GAME).then(answer => new Response(answer.body.pipeThrough(new DecompressionStream("gzip"))).arrayBuffer())
			.then(bytes => { game = new Uint8Array(bytes); });
	}
}

wire();
