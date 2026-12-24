#!/usr/bin/env node
/*
CLI.MJS

The converter from a command line (Node.js 18 or later, nothing to install):

    node cli.mjs halo.iso -o out                     CDs for the Mac, as many as it takes
    node cli.mjs maps/ -o out --image                one disk image
    node cli.mjs maps/bloodgulch.map -o out --maps   only the maps, turned
    node cli.mjs halo.iso --list                     what is there; nothing is written

    --only a10,bloodgulch    these maps alone (the menus, ui, are always kept)
    --game Halo.bin          the game, to put on the first disc
    --cd-size 650            for 74 minute discs (700 otherwise)
    --name "OpenCE Halo"     the discs' name
    --unpacked               maps not compressed: larger, sooner loaded
    --custom folder          Custom Edition's maps too: its maps folder, or
                             maps and the bitmaps.map, sounds.map and loc.map
                             of it beside them (or a map's file, of a folder
                             that has those). Give the option once for each
    --texture-size 512       the largest side of a custom map's textures
    --replace                write over what is in the output folder

The source is an image of the Xbox disc, a folder with its .map files, or the
files themselves.
*/

import { closeSync, createWriteStream, existsSync, mkdirSync, openSync, readFileSync, readSync, readdirSync, statSync } from "node:fs";
import { availableParallelism } from "node:os";
import { basename, dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";
import { deflateSync, inflateSync } from "node:zlib";

import { convert, inspect } from "./src/convert.js";
import { convertCustomEdition } from "./src/custom_edition.js";
import { findDisc, listDisc } from "./src/disc.js";
import { makeVolumes, whatIsMissing } from "./src/jobs.js";
import { MENUS, RESOURCE_MAPS, byOrder, customId, fileOf, idOf, isCustom, title } from "./src/maps.js";

const zlib = {
	inflate: (bytes, size) => inflateSync(bytes, { maxOutputLength: size + 4096 }),
	deflate: bytes => deflateSync(bytes),
};

function read({ path, offset, size }) {
	const file = openSync(path, "r"), out = new Uint8Array(size);
	let at = 0;
	while (at < size) {
		const got = readSync(file, out, at, Math.min(size - at, 1 << 28), offset + at);
		if (!got)
			break;
		at += got;
	}
	closeSync(file);
	return out.subarray(0, at);
}

async function find(sources) {
	const found = new Map();
	for (const source of sources) {
		const about = statSync(source);
		if (about.isDirectory()) {
			for (const name of readdirSync(source))
				if (/\.map$/i.test(name))
					found.set(idOf(name), { path: join(source, name), offset: 0, size: statSync(join(source, name)).size });
		} else if (/\.map$/i.test(source)) {
			found.set(idOf(source), { path: source, offset: 0, size: about.size });
		} else {
			const image = { size: about.size, read: async (offset, size) => read({ path: source, offset, size }) };
			const start = await findDisc(image);
			if (start < 0)
				throw new Error(`${source} is not an image of an Xbox disc`);
			for (const file of await listDisc(image, start))
				if (/(^|\/)maps\/[^/]+\.map$/i.test(file.path))
					found.set(idOf(file.path), { path: source, offset: file.offset, size: file.size });
		}
	}
	return [...found].map(([id, file]) => ({ id, file, size: file.size })).sort(byOrder);
}

/* Custom Edition's maps of these folders and files, each with the resource
maps of its folder */
function findCustom(sources) {
	const found = new Map();
	for (const source of sources) {
		const folder = statSync(source).isDirectory() ? source : dirname(source);
		const names = folder === source ? readdirSync(source).filter(name => /\.map$/i.test(name)) : [basename(source)];
		const beside = new Map(readdirSync(folder).map(name => [name.toLowerCase(), join(folder, name)]));
		const custom = Object.fromEntries(RESOURCE_MAPS.filter(name => beside.has(`${name}.map`)).map(name => [name, beside.get(`${name}.map`)]));
		for (const name of names) {
			if (RESOURCE_MAPS.includes(idOf(name)))
				continue;
			const path = join(folder, name), size = statSync(path).size;
			const { kind, custom: already } = inspect(read({ path, offset: 0, size: Math.min(size, 0x800) }));
			if (kind === "custom" || already)
				found.set(customId(name.replace(/\.map$/i, "")), { path, offset: 0, size, custom });
		}
	}
	return [...found].map(([id, file]) => ({ id, file, size: file.size }));
}

/* a file by pieces, at once */
function source(path) {
	const file = openSync(path, "r");
	return { size: statSync(path).size, read(offset, size) {
		const out = new Uint8Array(size);
		return out.subarray(0, readSync(file, out, 0, size, offset));
	} };
}

function turnAll(maps, packed, threads, side) {
	return new Promise((done, failed) => {
		const queue = [...maps].sort((a, b) => b.size - a.size);
		let left = queue.length;
		for (let index = 0; index < Math.min(threads, queue.length); index++) {
			const worker = new Worker(fileURLToPath(import.meta.url), { workerData: { packed, side } });
			let map;
			const next = () => {
				map = queue.shift();
				if (map)
					worker.postMessage(map.file);
				else
					worker.terminate();
			};
			worker.on("message", ({ error, bytes, tags, already, notes = [] }) => {
				if (error && isCustom(map.id)) {
					/* (anyone's map: the others are made without it) */
					console.log(`${fileOf(map.id).padEnd(20)} ${title(map.id).padEnd(30)} left out: ${error}`);
					maps.splice(maps.indexOf(map), 1);
					if (--left)
						next();
					else
						done(worker.terminate());
					return;
				}
				if (error) {
					failed(new Error(`${map.id}.map: ${error}`));
					return;
				}
				map.data = bytes;
				map.size = bytes.length;
				console.log(`${fileOf(map.id).padEnd(20)} ${title(map.id).padEnd(30)} ${already ? "converted already" : `${tags} tags`}`);
				for (const note of notes)
					console.log(`    ${note}`);
				if (--left)
					next();
				else
					done(worker.terminate());
			});
			worker.on("error", failed);
			next();
		}
	});
}

async function write(path, parts) {
	const out = createWriteStream(path);
	for (const part of parts)
		if (!out.write(part))
			await new Promise(drained => out.once("drain", drained));
	await new Promise((done, failed) => { out.on("error", failed); out.end(done); });
	console.log(`${path}: ${(statSync(path).size / 1e6).toFixed(0)} MB`);
}

async function main() {
	const { values, positionals } = parseArgs({ allowPositionals: true, options: {
		output: { type: "string", short: "o" }, maps: { type: "boolean" }, image: { type: "boolean" }, list: { type: "boolean" },
		only: { type: "string" }, game: { type: "string" }, "cd-size": { type: "string", default: "700" },
		name: { type: "string", default: "OpenCE Halo" }, unpacked: { type: "boolean" }, replace: { type: "boolean" },
		threads: { type: "string" }, custom: { type: "string", multiple: true }, "texture-size": { type: "string", default: "512" }, help: { type: "boolean", short: "h" },
	} });
	if (values.help || !(positionals.length || values.custom) || !(values.list || values.output)) {
		console.log(readFileSync(fileURLToPath(import.meta.url), "utf8").split("/*")[1].split("*/")[0].trim().split("\n").slice(2).join("\n"));
		return values.help ? 0 : 2;
	}
	if (!["650", "700"].includes(values["cd-size"]))
		throw new Error("--cd-size is 650 or 700");
	let maps = await find(positionals);
	const custom = findCustom(values.custom || []);
	if (values.only) {
		const wanted = values.only.toLowerCase().split(","), unknown = wanted.filter(id => !maps.some(map => map.id === id));
		if (unknown.length)
			throw new Error(`not there: ${unknown.join(", ")}`);
		maps = maps.filter(map => wanted.includes(map.id) || map.id === MENUS && !values.maps);
	}
	maps.push(...custom);
	if (!maps.length)
		throw new Error("no .map files there");
	if (values.list) {
		for (const map of maps) {
			const { kind } = inspect(read({ ...map.file, size: 0x800 }));
			console.log(`${map.id.padEnd(16)} ${title(map.id).padEnd(30)} ${(map.size / 1e6).toFixed(0).padStart(4)} MB  ${
				{ xbox: "to convert", custom: "Custom Edition's, to convert", converted: "converted already", pc: "a map of Halo for the PC, not Custom Edition: no use here" }[kind] || "not an Xbox map"}`);
		}
		return 0;
	}
	const kind = values.maps ? "maps" : values.image ? "image" : "cds", missing = whatIsMissing(maps.map(map => map.id));
	if (kind !== "maps" && missing)
		console.log(missing);
	mkdirSync(values.output, { recursive: true });
	const threads = Number(values.threads) || Math.max(1, Math.min(4, availableParallelism() - 1));
	await turnAll(maps, !values.unpacked, threads, Number(values["texture-size"]) || 512);
	if (!maps.length)
		return 1;
	const volumes = kind === "maps" ? maps.map(map => ({ file: fileOf(map.id), folder: isCustom(map.id) && maps.some(other => !isCustom(other.id)) ? "custom_maps" : "", parts: [map.data] })) :
		makeVolumes(maps, { game: values.game ? new Uint8Array(readFileSync(values.game)) : null, kind,
			cdSize: values["cd-size"], name: values.name });
	for (const volume of volumes) {
		if (volume.folder)
			mkdirSync(join(values.output, volume.folder), { recursive: true });
		const path = join(values.output, volume.folder || "", basename(volume.file));
		if (existsSync(path) && !values.replace)
			throw new Error(`${path} is there already (--replace writes over it)`);
		await write(path, volume.parts);
	}
	return 0;
}

if (isMainThread) {
	main().then(code => { process.exitCode = code; }, error => { console.error(error.message); process.exitCode = 1; });
} else {
	const layouts = JSON.parse(readFileSync(new URL("./src/layouts.json", import.meta.url), "utf8"));
	parentPort.on("message", async file => {
		try {
			if (file.custom && inspect(read({ ...file, size: 0x800 })).kind === "custom") {
				const wasm = readFileSync(new URL("./src/custom_edition.wasm", import.meta.url));
				const files = { map: source(file.path), ...Object.fromEntries(Object.entries(file.custom).map(([name, path]) => [name, source(path)])) };
				parentPort.postMessage(convertCustomEdition(files, wasm, layouts, { side: workerData.side }));
				return;
			}
			const bytes = read(file);
			const made = inspect(bytes).kind === "converted" ? { bytes, already: true } :
				await convert(bytes, layouts, zlib, { packed: workerData.packed });
			parentPort.postMessage(made);
		} catch (error) {
			parentPort.postMessage({ error: error.message });
		}
	});
}
