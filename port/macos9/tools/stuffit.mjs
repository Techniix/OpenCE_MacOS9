#!/usr/bin/env node
/*
STUFFIT.MJS

The game's folder as a Mac user expects a download: a StuffIt archive, which
StuffIt Expander (on every Mac OS 9 disc) turns into the folder by a double
click.

    node port/macos9/tools/stuffit.mjs Halo.bin out.sit [--probe OpenGLProbe.bin] [--licence title=file.txt ...]

The format is that of StuffIt 1.5 to 4: a header, then for each file one of
112 bytes and its two forks, stored or packed by LZW (as Unix's compress, 14
bits); folders are a pair of headers around what they hold.
*/

import { readFileSync, writeFileSync } from "node:fs";
import { parseArgs } from "node:util";

import { gameFolder, readMeFile } from "../converter/src/finder.js";
import { macBinary } from "../converter/src/hfs.js";

const STORED = 0, LZW = 2, FOLDER = 32, FOLDER_END = 33;
const BITS = 14, CLEAR = 256;

const CRC = Uint16Array.from({ length: 256 }, (_, value) => {
	for (let bit = 0; bit < 8; bit++)
		value = value & 1 ? value >> 1 ^ 0xa001 : value >> 1;
	return value;
});
const crc = bytes => {
	let sum = 0;
	for (const byte of bytes)
		sum = CRC[(sum ^ byte) & 0xff] ^ sum >> 8;
	return sum;
};

/* as `compress -b 14`, without its three first bytes. Codes are written in
groups of eight of one width: a group that a new width cuts short is filled up */
function pack(bytes) {
	const out = new Uint8Array(bytes.length * 2 + 64), codes = new Map();
	let at = 0, width = 9, next = 257, held = 0, count = 0, group = 0;
	const put = code => {
		held |= code << count;
		count += width;
		while (count >= 8) {
			out[at++] = held & 0xff;
			held >>>= 8;
			count -= 8;
		}
		group = (group + 1) % 8;
	};
	const fill = () => {
		while (group)
			put(0);
	};
	let code = bytes[0], seen = 0, from = 0, best = 0;
	for (let index = 1; index < bytes.length; index++) {
		const key = code << 8 | bytes[index], known = codes.get(key);
		if (known !== undefined) {
			code = known;
			continue;
		}
		put(code);
		if (next < 1 << BITS) {
			/* (the reader is a code behind in what it knows) */
			if (next > (1 << width) - 1 && width < BITS) {
				fill();
				width++;
			}
			codes.set(key, next++);
		} else if (index - seen >= 10000) {
			/* full: made anew when it packs worse than it did */
			const ratio = (index - from) / at;
			seen = index;
			if (ratio < best) {
				put(CLEAR);
				fill();
				codes.clear();
				width = 9;
				next = 257;
				best = 0;
			} else {
				best = ratio;
			}
		}
		code = bytes[index];
	}
	put(code);
	if (count)
		out[at++] = held & 0xff;
	return out.subarray(0, at);
}

const packed = bytes => {
	if (bytes.length < 64)
		return [STORED, bytes];
	const small = pack(bytes);
	return small.length < bytes.length ? [LZW, small] : [STORED, bytes];
};

function header({ name, type = "\0\0\0\0", creator = "\0\0\0\0", flags = 0, methods, sizes, sums, date }) {
	const out = Buffer.alloc(112);
	out[0] = methods[0];
	out[1] = methods[1];
	out[2] = name.length;
	out.write(name, 3, 31, "latin1");
	out.write(type, 66, 4, "latin1");
	out.write(creator, 70, 4, "latin1");
	out.writeUInt16BE(flags, 74);
	out.writeUInt32BE(date, 76);
	out.writeUInt32BE(date, 80);
	sizes.forEach((size, index) => out.writeUInt32BE(size, 84 + index * 4));
	out.writeUInt16BE(sums[0], 100);
	out.writeUInt16BE(sums[1], 102);
	out.writeUInt16BE(crc(out.subarray(0, 110)), 110);
	return out;
}

function entries(item, date) {
	if (item.items) {
		const inside = item.items.flatMap(one => entries(one, date)), size = inside.reduce((sum, part) => sum + part.length, 0);
		/* (its size: all that it holds, and the header that ends it) */
		const made = method => header({ name: item.name, flags: item.flags, methods: [method, method], sizes: [0, size + 112, 0, size + 112], sums: [0, 0], date });
		return [made(FOLDER), ...inside, made(FOLDER_END)];
	}
	const [data, resources] = [item.data, item.resources || new Uint8Array(0)];
	const [dataMethod, dataPacked] = packed(data), [resourceMethod, resourcePacked] = packed(resources);
	return [header({ ...item, methods: [resourceMethod, dataMethod],
		sizes: [resources.length, data.length, resourcePacked.length, dataPacked.length], sums: [crc(resources), crc(data)], date }),
	Buffer.from(resourcePacked), Buffer.from(dataPacked)];
}

export function stuffIt(items, when = new Date()) {
	const date = Math.floor(when.getTime() / 1000) - when.getTimezoneOffset() * 60 + 2082844800;
	const parts = items.flatMap(item => entries(item, date)), start = Buffer.alloc(22);
	start.write("SIT!", 0, "latin1");
	start.writeUInt16BE(items.length, 4);
	start.writeUInt32BE(22 + parts.reduce((sum, part) => sum + part.length, 0), 6);
	start.write("rLau", 10, "latin1");
	start[14] = 1;
	return Buffer.concat([start, ...parts]);
}

const { values, positionals: [game, output] } = parseArgs({ allowPositionals: true, options: {
	probe: { type: "string" }, licence: { type: "string", multiple: true, default: [] } } });
const others = values.probe ? [{ ...macBinary(new Uint8Array(readFileSync(values.probe))), name: "OpenGL Probe" }] : [];
if (values.licence.length)
	others.push({ name: "Licences", items: values.licence.map(given => {
		const [title, path] = given.split("=");
		return readMeFile(title, readFileSync(path, "utf8"));
	}) });
const archive = stuffIt([gameFolder({ app: macBinary(new Uint8Array(readFileSync(game))), others })]);
writeFileSync(output, archive);
console.log(`${output}: ${(archive.length / 1e6).toFixed(1)} MB`);
