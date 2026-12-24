/*
CUSTOM_EDITION.JS

A Halo Custom Edition map for the Mac: made a map of the Xbox's kind by
custom_edition.wasm (../custom_edition/convert_ce.c), then its numbers turned
as an Xbox map's are (convert.js).
*/

import { MapError, Swapper, structurePointers } from "./convert.js";

/* (enum resource_map_type's order, after the map itself) */
export const RESOURCES = ["bitmaps", "sounds", "loc"];

/* what is not a limit of size but of the machine: the side past which a
texture's largest level is left out */
export const TEXTURE_SIDES = { small: 256, normal: 512, large: 1024 };

const PIECE = 1 << 22;

/* wasm: its module's bytes. files: { map, bitmaps, sounds, loc }, each {
size, read(offset, size) }, which gives bytes at once, or missing */
class Converter {
	constructor(wasm, files, layouts, progress = () => {}) {
		this.files = [files.map, ...RESOURCES.map(name => files[name])];
		this.parts = [];
		this.size = 0;
		const instance = new WebAssembly.Instance(new WebAssembly.Module(wasm), {
			page: {
				read: (file, offset, size, to) => this.read(this.files[file], offset >>> 0, size >>> 0, to >>> 0),
				write: (offset, from, size) => this.write(offset >>> 0, from >>> 0, size >>> 0),
				pointers: (data, size, address, places, room) => {
					const found = structurePointers(this.bytes(data >>> 0, size >>> 0).slice(), address >>> 0, layouts);
					if (found.length > room >>> 0)
						return 0;
					new Uint32Array(this.exports.memory.buffer, places >>> 0, found.length).set(found);
					return found.length;
				},
				progress: part => progress(part / 1000),
			},
			/* (the C library's files, of which there are none) */
			wasi_snapshot_preview1: { fd_close: () => 8, fd_seek: () => 8, fd_write: () => 8 },
		});
		this.exports = instance.exports;
		this.exports._initialize();
	}

	bytes(at, size) {
		return new Uint8Array(this.exports.memory.buffer, at, size);
	}

	text(at) {
		const bytes = new Uint8Array(this.exports.memory.buffer, at);
		return new TextDecoder("windows-1252").decode(bytes.subarray(0, bytes.indexOf(0)));
	}

	read(file, offset, size, to) {
		if (!file || offset + size > file.size)
			return 0;
		for (let done = 0; done < size; done += PIECE) {
			const piece = file.read(offset + done, Math.min(PIECE, size - done));
			if (piece.length !== Math.min(PIECE, size - done))
				return 0;
			this.bytes(to + done, piece.length).set(piece);
		}
		return 1;
	}

	write(offset, from, size) {
		this.parts.push({ offset, data: this.bytes(from, size).slice() });
		this.size = Math.max(this.size, offset + size);
	}

	/* the resource maps the map needs, by name */
	needs() {
		const types = this.exports.needs(this.files[0].size);
		if (types < 0)
			throw new MapError(this.text(this.exports.message()));
		return RESOURCES.filter((name, index) => types & 2 << index);
	}

	convert(side) {
		const sizes = this.files.map(file => file ? file.size : 0);
		if (this.exports.convert(...sizes, side))
			throw new MapError(this.text(this.exports.message()));
		const out = new Uint8Array(this.size);
		for (const { offset, data } of this.parts)
			out.set(data, offset);
		this.parts = [];
		return out;
	}

	notes() {
		return this.text(this.exports.notes()).split("\n").filter(line => line);
	}
}

/* the files a Custom Edition map needs beside it: some of RESOURCES */
export const resourcesNeeded = (wasm, map) => new Converter(wasm, { map }).needs();

/* the same without the converter, by a source's first bytes and its table of
tags; read(offset, size) gives a promise of bytes. Each tag says whether a
resource map holds it (cache_file_formats.c) */
export async function resourcesNamed(read) {
	const view = async (offset, size) => { const bytes = await read(offset, size); return new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength); };
	const kinds = { 0x6269746d: 0, 0x736e6421: 1, 0x666f6e74: 2, 0x75737472: 2, 0x686d7420: 2 }, needed = new Set();
	try {
		const header = await view(0, 0x800), tags = header.getUint32(0x10, true), first = await view(tags, 0x28);
		const count = Math.min(first.getUint32(12, true), 0xffff), table = await view(tags + first.getUint32(0, true) - 0x40440000, count * 32);
		for (let index = 0; index < count; index++) {
			const kind = kinds[table.getUint32(index * 32, true)];
			if (kind !== undefined && table.getUint32(index * 32 + 24, true))
				needed.add(kind);
		}
	} catch {
		/* (a damaged map: the converter says so) */
	}
	return RESOURCES.filter((name, index) => needed.has(index));
}

/* { bytes, name, tags, notes } */
export function convertCustomEdition(files, wasm, layouts, { side = TEXTURE_SIDES.normal, note = () => {}, progress = () => {} } = {}) {
	const converter = new Converter(wasm, files, layouts, progress);
	const missing = converter.needs().filter(name => !files[name]);

	if (missing.length)
		throw new MapError(`it needs Custom Edition's ${missing.map(name => `${name}.map`).join(" and ")}`);
	note("unpack");
	const made = converter.convert(side);
	note("turn");
	const swapper = new Swapper(made, layouts), problems = [...swapper.problems].map(([what, times]) => `${what} (${times} times)`);
	const notes = converter.notes();
	/* (a map is by anyone: a tag the game's checks will correct or refuse is
	told of, not a reason to stop) */
	if (problems.length)
		notes.push(`Parts of it are not understood: ${problems.slice(0, 5).join("; ")}.`);
	return { bytes: swapper.output(), name: swapper.name, tags: swapper.tagCount, notes };
}
