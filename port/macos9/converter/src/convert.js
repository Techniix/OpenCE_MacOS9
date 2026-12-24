/*
CONVERT.JS

An Xbox map's numbers turned big-endian, for the PowerPC Mac: what
port/macos9/tools/map_swap.py does, in JavaScript, so that a web page can do
it on the player's own computer. test.mjs checks that the two write the same.

Every structure the tags reach is walked with its layout (layouts.json), and
each byte is given a part in one number, or in none. Only then is anything
written, so that data reached twice is turned once, and data reached in two
ways that disagree is an error, not a wrong map. Nothing moves.
*/

export class MapError extends Error {}

const HEADER_SIZE = 0x800, TAG_BASE = 0x803a6000;
/* a Custom Edition map's, which keeps it when made the Xbox's
(../custom_edition/convert_ce.c), and that converter's longs in the header */
const CUSTOM_EDITION_TAG_BASE = 0x40440000;
const CUSTOM_EDITION_AT = 0x70, CUSTOM_EDITION_SIGNATURE = 0x63654d63, CUSTOM_EDITION_LONGS = 5;
const TAG_HEADER_SIZE = 0x24, INSTANCE_SIZE = 0x20, BSP_HEADER_SIZE = 0x18, BUFFER_SIZE = 12;
const HEADER_LONGS = [0x00, 0x04, 0x08, 0x0c, 0x10, 0x14, 0x64, 0x7fc];
const SBSP = 0x73627370, SCNR = 0x73636e72;

/* what a byte is: not reached, padding, a byte by itself, or byte n of a
number of two or four */
const UNKNOWN = 0, PAD = 1, BYTE = 2, SHORT = 4, LONG = 8;
const FIRST = { 1: BYTE, 2: SHORT, 4: LONG };

const repeat = (value, count) => Array(count).fill(value);
/* struct data_array's fields, and hs_type_sizes (hs.c) */
const DATA_ARRAY = [...repeat(1, 32), 2, 2, 1, 1, 1, 1, 4, 2, 2, 2, 2, 4];
const HS_TYPE_SIZES = [0, 0, 0, 0, 0, 1, 4, 2, 4, 4, 4, 2, 2, 2, 2, 2, 2, 4, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 4, 4,
	2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2];
const HS_PRIMITIVE = 1, HS_GLOBAL = 4;
/* rasterizer_geometry.h's vertex types' vertices, as numbers */
const VERTICES = {
	0: repeat(4, 14), 1: repeat(4, 8), 2: repeat(4, 5), 3: [4, 2, 2],
	4: [...repeat(4, 14), 2, 2, 4, 4], 5: [...repeat(4, 6), 2, 2, 1, 1, 2],
};

const sum = list => list.reduce((total, value) => total + value, 0);

/* each byte's part, for numbers of these sizes one after another */
function kinds(sizes) {
	const parts = new Uint8Array(sum(sizes));
	let at = 0;

	for (const size of sizes)
		for (let byte = 0; byte < size; byte++)
			parts[at++] = FIRST[size] + byte;
	return parts;
}

const tag = group => String.fromCharCode(group >>> 24, group >>> 16 & 255, group >>> 8 & 255, group & 255);

/* what data the structures point to is made of: a number's size, or the
reader; null: it is in the file, not the tags, or not in a map at all */
const DATA_READERS = {
	"Bitmap.compressed color plate data": null,
	"Bitmap.processed pixel data": null,
	"SoundPermutation.samples": null,
	"SoundPermutation.mouth data": 1,
	"SoundPermutation.subtitle data": 1,
	"Font.pixels": 1,
	"HUDMessageText.text data": 2,
	"InputDeviceDefaults.device id": 1,
	"InputDeviceDefaults.profile": 1,
	"Meter.encoded stencil": 1,
	"StringListString.string": 1,
	"UnicodeStringListString.string": 2,
	"ScenarioEditorComment.comment": 1,
	"ScenarioSourceFile.source": 1,
	"Scenario.editor scenario data": 1,
	"Scenario.script string data": 1,
	"Scenario.script syntax data": "scripts",
	"ScenarioRecordedAnimation.recorded animation event stream": "recording",
	"ModelAnimationsAnimation.frame info": 4,
	"ModelAnimationsAnimation.default data": "animationDefaults",
	"ModelAnimationsAnimation.frame data": "animationFrames",
	"ScenarioStructureBSP.cluster data": 4,
	"ScenarioStructureBSP.sound pas data": 1,
	"ScenarioStructureBSPMaterial.uncompressed vertices": 4,
	"ScenarioStructureBSPMaterial.compressed vertices": "materialVertices",
};

/* what a file is, by its header (the first 2048 bytes) */
export function inspect(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const text = (at, size) => {
		let out = "";
		for (let index = 0; index < size && bytes[at + index]; index++)
			out += String.fromCharCode(bytes[at + index]);
		return out;
	};

	if (bytes.length < HEADER_SIZE)
		return { kind: "none" };
	if (text(0, 4) === "head" && text(0x7fc, 4) === "foot")
		return { kind: "converted", name: text(0x20, 32), length: view.getUint32(8),
			custom: view.getUint32(CUSTOM_EDITION_AT) === CUSTOM_EDITION_SIGNATURE };
	if (text(0, 4) !== "daeh" || text(0x7fc, 4) !== "toof")
		return { kind: "none" };
	const version = view.getUint32(4, true);
	return { kind: version === 5 ? "xbox" : version === 609 ? "custom" : version === 7 ? "pc" : "other", version,
		name: text(0x20, 32), build: text(0x40, 32), type: view.getUint16(0x60, true),
		length: view.getUint32(8, true) };
}

class Region {
	constructor(name, address, offset, data) {
		Object.assign(this, { name, address, offset, data });
		this.parts = new Uint8Array(data.length);
		this.view = new DataView(data.buffer, data.byteOffset, data.byteLength);
	}
}

export class Swapper {
	/* bytes: the map unpacked, its header first */
	constructor(bytes, layouts, address) {
		this.layouts = layouts;
		this.problems = new Map();
		this.templates = new Map();
		this.visited = new Set();
		this.open(bytes, layouts, address);
	}

	open(bytes) {
		const header = inspect(bytes);

		if (header.kind === "converted")
			throw new MapError("this map is converted already");
		if (header.kind === "pc")
			throw new MapError("a map of the PC version: only the Xbox disc's and Custom Edition's can be converted");
		if (header.kind !== "xbox")
			throw new MapError("not an Xbox map");
		if (bytes.length < header.length)
			throw new MapError(`the map is cut short (${bytes.length} bytes of ${header.length})`);
		this.bytes = bytes;
		this.name = header.name;
		const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
		this.custom = view.getUint32(CUSTOM_EDITION_AT, true) === CUSTOM_EDITION_SIGNATURE;
		this.base = this.custom ? CUSTOM_EDITION_TAG_BASE : TAG_BASE;
		this.tags = this.region("tags", this.base, view.getUint32(0x10, true), view.getUint32(0x14, true));
		this.regions = [this.tags];
		this.all = [this.tags];
		this.walk();
	}

	region(name, address, offset, size) {
		if (offset < HEADER_SIZE || offset + size > this.bytes.length)
			throw new MapError(`${name} is outside the file`);
		return new Region(name, address, offset, this.bytes.subarray(offset, offset + size));
	}

	problem(what) {
		this.problems.set(what, (this.problems.get(what) || 0) + 1);
	}

	/* ---------- memory */

	find(address, size) {
		for (const region of this.regions) {
			const offset = address - region.address;
			if (offset >= 0 && offset + size <= region.data.length)
				return region;
		}
		return null;
	}

	at(address, size) {
		const region = this.find(address, size);
		if (!region)
			throw new MapError(`${size} bytes at 0x${address.toString(16)} are outside the tags`);
		return region;
	}

	byte(address) { const region = this.at(address, 1); return region.data[address - region.address]; }
	short(address) { const region = this.at(address, 2); return region.view.getUint16(address - region.address, true); }
	long(address) { const region = this.at(address, 4); return region.view.getUint32(address - region.address, true); }
	integer(address) { return this.long(address) | 0; }

	/* gives count elements of template's bytes their parts */
	mark(address, template, count, what) {
		const size = template.length, total = size * count, region = this.find(address, total);

		if (!region) {
			this.problem(`${what}: outside the tags`);
			return false;
		}
		const parts = region.parts, start = address - region.address;
		/* (padding gives way to whatever another structure says is there) */
		for (let at = start, inside = 0; at < start + total; at++) {
			const old = parts[at], value = template[inside];
			if (old > PAD && value > PAD && old !== value) {
				this.problem(`${what}: read in two ways that disagree`);
				return false;
			}
			if (++inside === size)
				inside = 0;
		}
		for (let at = start, inside = 0; at < start + total; at++) {
			const old = parts[at], value = template[inside];
			if (old <= PAD && value > old)
				parts[at] = value;
			if (++inside === size)
				inside = 0;
		}
		return true;
	}

	numbers(address, sizes, count, what) {
		return this.mark(address, kinds(sizes), count, what);
	}

	text(address, what) {
		const region = this.find(address, 1);
		if (!region) {
			this.problem(`${what}: outside the tags`);
			return;
		}
		const start = address - region.address;
		let end = start;
		while (end < region.data.length && region.data[end])
			end++;
		this.numbers(address, [1], Math.min(end + 1, region.data.length) - start, what);
	}

	/* ---------- structures */

	template(name) {
		let made = this.templates.get(name);
		if (!made) {
			const [size, numbers, links, fields] = this.layouts.structures[name];
			const parts = new Uint8Array(size);
			let at = 0;
			for (const [count, width] of numbers) {
				if (!width) {
					parts.fill(PAD, at, at + count);
					at += count;
					continue;
				}
				for (let index = 0; index < count; index++)
					for (let byte = 0; byte < width; byte++)
						parts[at++] = FIRST[width] + byte;
			}
			made = { size, parts, links, fields };
			this.templates.set(name, made);
		}
		return made;
	}

	structures(address, name, count) {
		const key = `${address}/${name}/${count}`;
		if (count <= 0 || this.visited.has(key))
			return;
		this.visited.add(key);
		const { size, parts, links } = this.template(name);
		if (name === "ScenarioScriptNode")
			throw new MapError("script nodes are read by scripts()");
		if (!this.mark(address, parts, count, name))
			return;
		const special = this["in" + name];
		if (!links.length && !special)
			return;
		for (let index = 0; index < count; index++) {
			const element = address + index * size;
			for (const link of links)
				this.link(element, name, link);
			if (special)
				special.call(this, element);
		}
	}

	link(element, structure, [offset, name, kind, target]) {
		const what = `${structure}.${name}`;
		if (kind === 1) {
			const count = this.integer(element + offset);
			if (count > 0)
				this.structures(this.long(element + offset + 4), target, count);
		} else if (kind === 3) {
			const pointer = this.long(element + offset + 4);
			if (pointer)
				this.text(pointer, what);
		} else {
			const size = this.integer(element + offset), pointer = this.long(element + offset + 12);
			const reader = DATA_READERS[what];
			if (reader === undefined)
				throw new MapError(`no reader for ${what}`);
			if (size <= 0 || reader === null)
				return;
			if (typeof reader === "number") {
				const whole = Math.floor(size / reader);
				this.numbers(pointer, [reader], whole, what);
				this.numbers(pointer + whole * reader, [1], size % reader, what);
			} else {
				this[reader](element, pointer, size, what);
			}
		}
	}

	/* ---------- data the structures only point to */

	/* a data_array of hs_syntax_nodes, saved whole. A node's value is as its
	type is stored: a short at the value's first bytes, a boolean its first
	byte; the index of a global or of a node is a long */
	scripts(element, pointer, size, what) {
		this.numbers(pointer, DATA_ARRAY, 1, what);
		const count = Math.floor((size - 0x38) / 0x14), first = pointer + 0x38;
		const region = this.find(first, count * 0x14);
		if (!region)
			return;
		const nodes = {};
		for (const [width, rest] of [[4, [4]], [2, [2, 1, 1]], [1, [1, 1, 1, 1]]])
			nodes[width] = kinds([2, 2, 2, 2, 4, 4, ...rest]);
		for (let index = 0; index < count; index++) {
			const at = first - region.address + index * 0x14, data = region.data;
			const type = data[at + 4] | data[at + 5] << 8, flags = data[at + 6];
			let width = 4;
			if ((data[at] || data[at + 1]) && flags & HS_PRIMITIVE && !(flags & HS_GLOBAL) && type < HS_TYPE_SIZES.length)
				width = HS_TYPE_SIZES[type] || 4;
			region.parts.set(nodes[width], at);
		}
	}

	/* recorded_animation_playback.c: a unit control, version 4's yaws and
	pitches, then events to the one that ends them */
	recording(element, pointer, size, what) {
		const version = this.byte(element + 0x20), controlVersion = this.byte(element + 0x22);
		let sizes = [1, 1, 2, 2, 2, ...repeat(4, 11)];
		for (const extra of [4, 2, 2].slice(0, Math.min(Math.max(controlVersion, 1), 4) - 1))
			sizes.push(extra);
		if (version === 4)
			sizes.push(...repeat(2, 6));
		const end = pointer + size;
		if (version < 1 || version > 4 || size < sum(sizes)) {
			this.problem(`${what}: version ${version}, ${size} bytes`);
			return;
		}
		this.numbers(pointer, sizes, 1, what);
		let at = pointer + sum(sizes), ended = false;
		while (!ended && at < end) {
			let kind;
			if (version === 4) {
				const header = this.byte(at);
				kind = header >> 2;
				sizes = [1, ...[[], [], [1], [2]][header & 3]];
				if (kind === 2 || kind === 3)
					sizes.push(1);
				else if (kind === 4 || kind === 5)
					sizes.push(2);
				else if (kind === 6)
					sizes.push(4, 4);
				else if (kind >= 7 && kind <= 14)
					sizes.push(1, 1);
				else if (kind >= 15 && kind <= 22)
					sizes.push(2, 2);
			} else {
				kind = this.short(at) << 16 >> 16;
				this.short(at + 2);
				sizes = [2, 2];
				if (kind === 2 || kind === 3)
					sizes.push(1, 1);
				else if (kind === 4 || kind === 5)
					sizes.push(2);
				else if (kind === 6 || (kind >= 16 && kind <= 22))
					sizes.push(4, 4);
				else if (kind >= 9 && kind <= 15)
					sizes.push(4, 4, 4);
			}
			if (kind < 0 || kind > 22 || at + sum(sizes) > end) {
				this.problem(`${what}: an event the game does not have`);
				return;
			}
			this.numbers(at, sizes, 1, what);
			at += sum(sizes);
			ended = kind === 1;
		}
		if (at < end)
			this.mark(at, new Uint8Array([PAD]), end - at, what);
	}

	animation(element) {
		const fields = this.template("ModelAnimationsAnimation").fields;
		const nodes = this.short(element + fields["node count"]);
		const moving = name => {
			const low = this.long(element + fields[name]), high = this.long(element + fields[name] + 4);
			return Array.from({ length: Math.min(nodes, 64) }, (_, node) =>
				node < 32 ? low >>> node & 1 : high >>> node - 32 & 1);
		};
		return {
			frames: this.short(element + fields["frame count"]),
			compressed: this.short(element + fields.flags) & 1,
			at: this.long(element + fields["offset to compressed data"]),
			rotation: moving("node rotation flag data"),
			translation: moving("node transform flag data"),
			scale: moving("node scale flag data"),
		};
	}

	/* model_animations.c: node by node, a rotation of four shorts, a
	translation of three reals and a scale, those that move or those that do not */
	pose(animation, wanted) {
		const sizes = [];
		animation.rotation.forEach((rotation, node) => {
			if (rotation === wanted)
				sizes.push(2, 2, 2, 2);
			if (animation.translation[node] === wanted)
				sizes.push(4, 4, 4);
			if (animation.scale[node] === wanted)
				sizes.push(4);
		});
		return sizes;
	}

	animationDefaults(element, pointer, size, what) {
		const animation = this.animation(element), sizes = this.pose(animation, 0);
		if (sum(sizes) !== size) {
			this.problem(`${what}: ${animation.compressed ? "compressed, " : ""}not one pose`);
			return;
		}
		this.numbers(pointer, sizes, 1, what);
	}

	animationFrames(element, pointer, size, what) {
		const animation = this.animation(element);
		const plain = animation.compressed ? animation.at : size, sizes = this.pose(animation, 1);
		if (plain && sum(sizes) * animation.frames !== plain) {
			this.problem(`${what}: not ${animation.frames} frames`);
			return;
		}
		if (plain && sizes.length)
			this.numbers(pointer, sizes, animation.frames, what);
		if (animation.compressed)
			this.keyframes(pointer + animation.at, size - animation.at, animation, what);
	}

	/* compressed frames: eleven offsets, the rotations' keyframe lists
	(longs), then what the offsets lead to, in their order */
	keyframes(pointer, size, animation, what) {
		const contents = [2, 2, 2, 4, 2, 4, 4, 4, 2, 4, 4];
		const places = contents.map((width, index) => [this.integer(pointer + index * 4), width])
			.filter(([offset]) => offset > 0 && offset < size).sort((a, b) => a[0] - b[0] || a[1] - b[1]);
		this.numbers(pointer, [4], 11, what);
		this.numbers(pointer + 44, [4], sum(animation.rotation), what);
		places.forEach(([start, width], index) => {
			const stop = index + 1 < places.length ? places[index + 1][0] : size;
			if (stop > start)
				this.numbers(pointer + start, [width], Math.floor((stop - start) / width), what);
		});
	}

	/* ---------- what the tags' layouts leave to the game */

	/* a D3DVertexBuffer's or D3DIndexBuffer's data's address, or 0 */
	buffer(pointer) {
		if (!pointer || !this.find(pointer, BUFFER_SIZE))
			return 0;
		const address = this.long(pointer + 4);
		return this.find(address, 1) ? address : 0;
	}

	vertices(address, kind, count, what) {
		if (!address)
			return;
		if (!VERTICES[kind]) {
			this.problem(`${what}: of type ${kind}`);
			return;
		}
		this.numbers(address, VERTICES[kind], count, what);
	}

	/* a part's strip and vertices, through its D3D buffers */
	inModelGeometryPart(element) {
		const fields = this.template("ModelGeometryPart").fields;
		const strip = element + fields["triangle buffer type"], part = element + fields["vertex type"];
		const indices = this.buffer(this.long(strip + 12)), count = this.long(strip + 4);
		if (indices)
			this.numbers(indices, [2], this.short(strip) === 1 ? count + 2 : count * 3, "a model's strip");
		this.vertices(this.buffer(this.long(part + 16)), this.short(part), this.long(part + 4), "a model's vertices");
	}

	materialBuffers(element) {
		const fields = this.template("ScenarioStructureBSPMaterial").fields;
		return ["rendered", "lightmap"].map(name => element + fields[`${name} vertices type`]);
	}

	inScenarioStructureBSPMaterial(element) {
		for (const at of this.materialBuffers(element))
			this.vertices(this.buffer(this.long(at + 16)), this.short(at), this.long(at + 4), "a level's vertices");
	}

	/* a material's compressed vertices: the rendered, then the lightmap's */
	materialVertices(element, pointer, size, what) {
		let at = 0;
		for (const [index, place] of this.materialBuffers(element).entries()) {
			const kind = [1, 3][index], count = this.long(place + 4), length = sum(VERTICES[kind]) * count;
			if (at + length > size) {
				this.problem(`${what}: ${size} bytes are too few`);
				return;
			}
			this.vertices(pointer + at, kind, count, what);
			at += length;
		}
	}

	/* ---------- the map */

	/* the tags' or a structure bsp's header's vertex and index buffers */
	header(address, size, what) {
		this.numbers(address, [4], size / 4, what);
		const first = address + (size === TAG_HEADER_SIZE ? 0x10 : 0x04);
		for (const place of [first, first + 8]) {
			const count = this.long(place);
			if (count)
				this.numbers(this.long(place + 4), [4], BUFFER_SIZE / 4 * count, `${what}'s buffers`);
		}
	}

	walk() {
		this.header(this.base, TAG_HEADER_SIZE, "the tags' header");
		const instances = this.long(this.base), scenarioIndex = this.long(this.base + 4), count = this.long(this.base + 12);
		if (this.long(this.base + 0x20) !== 0x74616773)
			throw new MapError("the tags have no header");
		this.numbers(instances, [4], INSTANCE_SIZE / 4 * count, "the tags' table");
		this.tagCount = count;
		for (let index = 0; index < count; index++) {
			const instance = instances + index * INSTANCE_SIZE;
			const group = this.long(instance), name = this.long(instance + 16), address = this.long(instance + 20);
			const structure = this.layouts.groups[group];
			if (name)
				this.text(name, "a tag's name");
			if (!structure && (address || !this.custom))
				this.problem(`a tag of an unknown group, ${tag(group)}`);
			else if (structure && address && group !== SBSP)
				this.structures(address, structure, 1);
		}
		const scenario = instances + (scenarioIndex & 0xffff) * INSTANCE_SIZE;
		if (this.long(scenario) !== SCNR)
			throw new MapError("the map has no scenario");
		const block = this.long(scenario + 20) + this.template("Scenario").fields.bsps;
		const bspCount = this.long(block), references = this.long(block + 4);
		const step = this.template("ScenarioBSP").size;
		for (let index = 0; index < bspCount; index++) {
			const at = references + index * step;
			const address = this.long(at + 8);
			const region = this.region(`structure bsp ${index}`, address, this.long(at), this.long(at + 4));
			/* (each loads where the last did: with the tags, but without the
			other bsps) */
			this.regions = [this.tags, region];
			for (const key of this.visited) {
				const start = Number(key.slice(0, key.indexOf("/")));
				if (start < this.base || start >= this.base + this.tags.data.length)
					this.visited.delete(key);
			}
			this.all.push(region);
			this.header(address, BSP_HEADER_SIZE, region.name);
			if (this.long(address + 0x14) !== SBSP)
				throw new MapError(`${region.name} has no header`);
			this.structures(this.long(address), "ScenarioStructureBSP", 1);
		}
		this.regions = [this.tags];
	}

	/* the bytes nothing reached that are not zero, and all there are */
	counts() {
		let unknown = 0, known = 0, total = 0;
		for (const region of this.all) {
			total += region.data.length;
			for (let at = 0; at < region.data.length; at++) {
				if (region.parts[at])
					known++;
				else if (region.data[at])
					unknown++;
			}
		}
		return { unknown, known, total };
	}

	/* the map with its numbers turned round */
	output() {
		const out = this.bytes.slice();
		for (const { offset, data, parts } of this.all) {
			for (let at = 0; at < data.length; at++) {
				if (parts[at] === LONG) {
					out[offset + at] = data[at + 3];
					out[offset + at + 1] = data[at + 2];
					out[offset + at + 2] = data[at + 1];
					out[offset + at + 3] = data[at];
					at += 3;
				} else if (parts[at] === SHORT) {
					out[offset + at] = data[at + 1];
					out[offset + at + 1] = data[at];
					at++;
				}
			}
		}
		for (const at of HEADER_LONGS)
			out.subarray(at, at + 4).reverse();
		for (let index = 0; this.custom && index < CUSTOM_EDITION_LONGS; index++)
			out.subarray(CUSTOM_EDITION_AT + index * 4, CUSTOM_EDITION_AT + index * 4 + 4).reverse();
		/* (the scenario's type, a short) */
		out.subarray(0x60, 0x62).reverse();
		return out;
	}
}

/* a structure bsp of a Custom Edition map, that loads to an address, by
itself: where its pointers are */
class Structure extends Swapper {
	open(bytes, layouts, address) {
		this.pointers = new Set();
		this.all = this.regions = [new Region("structure bsp", address, 0, bytes)];
		this.structures(this.long(address), "ScenarioStructureBSP", 1);
	}

	link(element, structure, link) {
		const [offset, name, kind] = link;
		this.pointers.add(element + offset + (kind === 2 ? 12 : 4) - this.regions[0].address);
		/* (it has no compressed vertices yet) */
		if (name !== "compressed vertices")
			super.link(element, structure, link);
	}

	buffer() {
		return 0;
	}
}

/* their places in its data; none if it is not understood */
export function structurePointers(bytes, address, layouts) {
	const structure = new Structure(bytes, layouts, address);
	/* (its references' names are in the map's tags, which are not here) */
	return [...structure.problems.keys()].every(what => what.endsWith("outside the tags")) ? [...structure.pointers] : [];
}

/* whether a map's body is a zlib stream (the retail disc's maps are) */
export function isPacked(file) {
	return file.length > HEADER_SIZE + 2 && (file[HEADER_SIZE] & 0x0f) === 8 &&
		(file[HEADER_SIZE] << 8 | file[HEADER_SIZE + 1]) % 31 === 0;
}

function joined(header, body, size) {
	const out = new Uint8Array(size);
	out.set(header);
	out.set(body, HEADER_SIZE);
	return out;
}

/* a map's file converted: { bytes, name, tags, unknown, unpacked }. zlib is
{ inflate(bytes, size), deflate(bytes) }, which may be promises. packed:
whether the result is a zlib stream again, as the disc's is */
export async function convert(file, layouts, zlib, { packed = true, note = () => {} } = {}) {
	const header = inspect(file), was = header.kind === "xbox" && isPacked(file);
	let bytes = file;

	if (was) {
		note("unpack");
		const size = header.length - HEADER_SIZE;
		const body = await zlib.inflate(file.subarray(HEADER_SIZE), size);
		if (body.length < size)
			throw new MapError("its packed data is damaged");
		bytes = joined(file.subarray(0, HEADER_SIZE), body, HEADER_SIZE + body.length);
	}
	note("turn");
	const swapper = new Swapper(bytes, layouts);
	const problems = [...swapper.problems].map(([what, times]) => `${what} (${times} times)`);
	if (problems.length)
		throw new MapError(`parts of it are not understood: ${problems.slice(0, 3).join("; ")}`);
	const turned = swapper.output();
	const result = { name: swapper.name, tags: swapper.tagCount, unknown: swapper.counts().unknown, unpacked: turned.length };
	if (!was || !packed)
		return { ...result, bytes: turned };
	note("pack");
	const body = await zlib.deflate(turned.subarray(HEADER_SIZE));
	return { ...result, bytes: joined(turned.subarray(0, HEADER_SIZE), body, Math.ceil((HEADER_SIZE + body.length) / 0x1000) * 0x1000) };
}
