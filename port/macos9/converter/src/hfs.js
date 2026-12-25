/*
HFS.JS

A Mac OS standard (HFS) volume, made whole: the disc a Mac opens, with each
file's type, creator and resources. Nothing is ever changed in it after, so
its files lie one after another and the volume has no room to spare.

hfsVolume({ name, items, date, flags, window }) gives the volume in parts, Uint8Arrays and
what the files' data was given as (a Blob, say), to be put end to end. An
item is a folder, { name, items }, or a file, { name, data, resources, type,
creator, flags }; data and resources have a length or a size. For the Finder,
either may have a place, [across, down] in its folder's window, and a folder its
flags and its window, [top, left, bottom, right] on the screen; the disc's own
opens by itself when it has one.
*/

const BLOCK = 512, NODE = 512;
const EPOCH = 2082844800; /* (from 1904 to 1970) */
const LEAF = -1, INDEX = 0, HEADER = 1;
const ROOT_PARENT = 1, ROOT = 2, FIRST_FILE = 16;

const sizeOf = data => data ? data.size ?? data.length : 0;

class Bytes {
	constructor(size) {
		this.bytes = new Uint8Array(size);
		this.view = new DataView(this.bytes.buffer);
		this.at = 0;
	}
	seek(at) { this.at = at; return this; }
	u8(...values) { for (const value of values) this.view.setUint8(this.at++, value & 0xff); return this; }
	u16(...values) { for (const value of values) { this.view.setUint16(this.at, value & 0xffff); this.at += 2; } return this; }
	u32(...values) { for (const value of values) { this.view.setUint32(this.at, value >>> 0); this.at += 4; } return this; }
	text(value, size = value.length) {
		for (let index = 0; index < size; index++)
			this.u8(index < value.length ? value.charCodeAt(index) : 0);
		return this;
	}
	/* a Pascal string in a field of size bytes */
	pascal(value, size) { return this.u8(value.length).text(value, size - 1); }
	skip(size) { this.at += size; return this; }
	set(bytes) { this.bytes.set(bytes, this.at); this.at += bytes.length; return this; }
}

/* the File Manager's order of names, for those that are plain ASCII */
const folded = name => name.toUpperCase();
const byKey = (a, b) => a.parent - b.parent || (folded(a.name) < folded(b.name) ? -1 : folded(a.name) > folded(b.name) ? 1 : 0);

function key({ parent, name }, fixed) {
	const length = fixed ? 37 : 6 + name.length;
	const out = new Bytes(length + 1 + (length + 1) % 2);
	out.u8(length, 0).u32(parent).u8(name.length).text(name);
	return out.bytes;
}

/* the nodes of a B*-tree, its header first; records are { parent, name, data } in order */
function tree(records, keyLength, minimum) {
	const nodes = [null];
	const node = (kind, height, contents) => {
		const out = new Bytes(NODE);
		out.u32(0, 0).u8(kind, height).u16(contents.length, 0);
		const offsets = [];
		for (const bytes of contents) {
			offsets.push(out.at);
			out.set(bytes);
		}
		offsets.push(out.at);
		offsets.forEach((offset, index) => out.view.setUint16(NODE - 2 * (index + 1), offset));
		return out;
	};
	/* a level: its records in as few nodes as hold them; the first of each */
	const level = (kind, height, entries) => {
		const firsts = [], made = [];
		let contents = [], room = 0, first;
		const flush = () => {
			if (contents.length) {
				firsts.push({ parent: first.parent, name: first.name, node: nodes.length });
				made.push(nodes.length);
				nodes.push(node(kind, height, contents));
			}
			contents = [];
			room = NODE - 14 - 2;
		};
		flush();
		for (const entry of entries) {
			if (entry.bytes.length + 2 > room)
				flush();
			if (!contents.length)
				first = entry;
			contents.push(entry.bytes);
			room -= entry.bytes.length + 2;
		}
		flush();
		made.forEach((number, index) => {
			nodes[number].view.setUint32(0, made[index + 1] || 0);
			nodes[number].view.setUint32(4, made[index - 1] || 0);
		});
		return firsts;
	};
	const join = (a, b) => { const out = new Uint8Array(a.length + b.length); out.set(a); out.set(b, a.length); return out; };
	let depth = 0, root = 0, firstLeaf = 0, lastLeaf = 0;

	if (records.length) {
		let firsts = level(LEAF, ++depth, records.map(record => ({ ...record, bytes: join(key(record), record.data) })));
		firstLeaf = firsts[0].node;
		lastLeaf = firsts[firsts.length - 1].node;
		while (firsts.length > 1)
			firsts = level(INDEX, ++depth, firsts.map(entry =>
				({ ...entry, bytes: join(key(entry, true), new Bytes(4).u32(entry.node).bytes) })));
		root = firsts[0].node;
	}
	const total = Math.max(minimum, nodes.length), out = new Bytes(total * NODE), header = new Bytes(NODE);
	if (total > 2048)
		throw new Error("too many files for the disc's catalog");
	header.u32(0, 0).u8(HEADER, 0).u16(3, 0);
	header.u16(depth).u32(root, records.length, firstLeaf, lastLeaf).u16(NODE, keyLength).u32(total, total - nodes.length);
	header.seek(14 + 106 + 128);
	for (let index = 0; index < nodes.length; index++)
		header.bytes[header.at + (index >> 3)] |= 0x80 >> (index & 7);
	[14, 120, 248, 504].forEach((offset, index) => header.view.setUint16(NODE - 2 * (index + 1), offset));
	nodes[0] = header;
	nodes.forEach((made, index) => out.seek(index * NODE).set(made.bytes));
	return out.bytes;
}

export function hfsVolume({ name, items, date = new Date(), flags = 0, window = null }) {
	const now = Math.floor(date.getTime() / 1000) - date.getTimezoneOffset() * 60 + EPOCH;
	const folders = [{ id: ROOT, parent: ROOT_PARENT, name, items, flags, window }], files = [];
	let next = FIRST_FILE;

	const checked = (value, longest) => {
		/* (the one name with such a letter in it: a folder's own icon) */
		if (value === "Icon\r")
			return;
		if (!value.length || value.length > longest || /[:\0-\x1f\x7f-\uffff]/.test(value))
			throw new Error(`"${value}" is not a name for a Mac disc`);
	};
	checked(name, 27);
	for (let index = 0; index < folders.length; index++) {
		for (const item of folders[index].items) {
			checked(item.name, 31);
			(item.items ? folders : files).push({ ...item, id: next++, parent: folders[index].id });
		}
	}

	/* the size of an allocation block: a volume has at most 65,535, and a CD
	is read by 2,048 bytes */
	const contents = files.flatMap(file => [file.data, file.resources]).map(sizeOf);
	const nodes = Math.ceil((folders.length + files.length) * 1.5 / 2) + 8;
	let allocation = 2048, blocks;
	for (;; allocation += 2048) {
		blocks = [...contents, NODE, nodes * NODE].reduce((total, size) => total + Math.ceil(size / allocation), 0) + 1;
		if (blocks <= 65000)
			break;
	}
	const place = { next: 0 };
	const allot = size => {
		const extent = [place.next, Math.ceil(size / allocation)];
		place.next += extent[1];
		return size ? extent : [0, 0];
	};
	const extentsSize = Math.ceil(NODE / allocation) * allocation;
	const extentsTree = tree([], 7, extentsSize / NODE), extents = allot(extentsTree.length);

	/* the catalog: its size does not depend on what is in it */
	const catalogSize = Math.ceil(nodes * NODE / allocation) * allocation;
	const catalogExtent = allot(catalogSize);
	for (const file of files) {
		file.dataExtent = allot(sizeOf(file.data));
		file.resourceExtent = allot(sizeOf(file.resources));
	}
	const records = [];
	const thread = (id, parent, threadName) => records.push({ parent: id, name: "",
		data: new Bytes(46).u8(3, 0).skip(8).u32(parent).pascal(threadName, 32).bytes });
	for (const folder of folders) {
		records.push({ parent: folder.parent, name: folder.name, data: new Bytes(70).u8(1, 0).u16(0, folder.items.length)
			.u32(folder.id, now, now, 0).u16(...folder.window || [0, 0, 0, 0]).u16(folder.flags || 0)
			.u16(...folder.place ? [folder.place[1], folder.place[0]] : [0, 0]).u16(folder.window ? 0x0100 : 0).bytes });
		thread(folder.id, folder.parent, folder.name);
	}
	for (const file of files) {
		const { dataExtent, resourceExtent } = file, data = sizeOf(file.data), resources = sizeOf(file.resources);
		records.push({ parent: file.parent, name: file.name, data: new Bytes(102).u8(2, 0, 0, 0)
			.text(file.type || "????", 4).text(file.creator || "????", 4).u16(file.flags || 0)
			.u16(...file.place ? [file.place[1], file.place[0]] : [0, 0], 0).u32(file.id)
			.u16(dataExtent[0]).u32(data, dataExtent[1] * allocation)
			.u16(resourceExtent[0]).u32(resources, resourceExtent[1] * allocation).u32(now, now, 0)
			.skip(16).u16(0).u16(...dataExtent, 0, 0, 0, 0).u16(...resourceExtent, 0, 0, 0, 0).bytes });
	}
	records.sort(byKey);
	const catalog = tree(records, 37, catalogSize / NODE);
	if (catalog.length > catalogSize)
		throw new Error("the disc's catalog has outgrown its room");

	/* what goes before the allocation blocks, a CD's sector whole */
	/* (nor is a volume smaller than a floppy disk's) */
	const total = Math.max(place.next + 1, Math.ceil(2 ** 20 / allocation)), bitmapBlocks = Math.ceil(total / 8 / BLOCK);
	const first = Math.ceil((3 + bitmapBlocks) / 4) * 4;
	const head = new Bytes(first * BLOCK);
	for (let index = 0; index < place.next; index++)
		head.bytes[3 * BLOCK + (index >> 3)] |= 0x80 >> (index & 7);
	const block = new Bytes(BLOCK);
	block.u16(0x4244).u32(now, now).u16(0x0100, folders[0].items.filter(item => !item.items).length, 3, 0, total)
		.u32(allocation, allocation * 4).u16(first).u32(next).u16(total - place.next).pascal(name, 28).u32(0).u16(0).u32(1)
		.u32(extentsTree.length, catalog.length).u16(folders[0].items.filter(item => item.items).length)
		.u32(files.length, folders.length - 1)
		/* (the third of these: the folder whose window the Finder opens) */
		.u32(0, 0, window ? ROOT : 0, 0, 0, 0, 0, 0).u16(0, 0, 0)
		.u32(extentsTree.length).u16(...extents, 0, 0, 0, 0).u32(catalog.length).u16(...catalogExtent, 0, 0, 0, 0);
	head.seek(2 * BLOCK).set(block.bytes);

	const parts = [head.bytes];
	const padded = data => {
		const size = sizeOf(data), rest = Math.ceil(size / allocation) * allocation - size;
		if (size)
			parts.push(data);
		if (rest)
			parts.push(new Uint8Array(rest));
	};
	padded(extentsTree);
	padded(catalog);
	for (const file of files) {
		padded(file.data);
		padded(file.resources);
	}
	/* the blocks to spare, then the second copy of the volume's record, one
	block from the end */
	const tail = new Bytes((total - place.next) * allocation + 2048);
	tail.seek(tail.bytes.length - 2 * BLOCK).set(block.bytes);
	parts.push(tail.bytes);
	return parts;
}

/* a MacBinary file (the game as it is built) as a file for hfsVolume */
export function macBinary(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const text = (at, size) => String.fromCharCode(...bytes.subarray(at, at + size));
	const data = view.getUint32(83), resources = view.getUint32(87), start = 128 + Math.ceil(data / 128) * 128;

	if (bytes[0] || bytes[74] || !bytes[1] || bytes[1] > 63 || start + resources > bytes.length)
		throw new Error("not a MacBinary file");
	return { name: text(2, bytes[1]), type: text(65, 4), creator: text(69, 4), flags: (bytes[73] << 8 | bytes[101]) & 0xfeff,
		data: bytes.subarray(128, 128 + data), resources: bytes.subarray(start, start + resources) };
}
