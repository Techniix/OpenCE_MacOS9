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
    --replace                write over what is in the output folder

The source is an image of the Xbox disc, a folder with its .map files, or the
files themselves.
*/

import { closeSync, createWriteStream, existsSync, mkdirSync, openSync, readFileSync, readSync, readdirSync, statSync } from "node:fs";
import { availableParallelism } from "node:os";
import { basename, join } from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";
import { deflateSync, inflateSync } from "node:zlib";

import { convert, inspect } from "./src/convert.js";
import { findDisc, listDisc } from "./src/disc.js";
import { makeVolumes, whatIsMissing } from "./src/jobs.js";
import { MENUS, byOrder, idOf, title } from "./src/maps.js";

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

function turnAll(maps, packed, threads) {
	return new Promise((done, failed) => {
		const queue = [...maps].sort((a, b) => b.size - a.size);
		let left = queue.length;
		for (let index = 0; index < Math.min(threads, queue.length); index++) {
			const worker = new Worker(fileURLToPath(import.meta.url), { workerData: { packed } });
			let map;
			const next = () => {
				map = queue.shift();
				if (map)
					worker.postMessage(map.file);
				else
					worker.terminate();
			};
			worker.on("message", ({ error, bytes, tags, already }) => {
				if (error) {
					failed(new Error(`${map.id}.map: ${error}`));
					return;
				}
				map.data = bytes;
				map.size = bytes.length;
				console.log(`${`${map.id}.map`.padEnd(20)} ${title(map.id).padEnd(30)} ${already ? "converted already" : `${tags} tags`}`);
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
		threads: { type: "string" }, help: { type: "boolean", short: "h" },
	} });
	if (values.help || !positionals.length || !(values.list || values.output)) {
		console.log(readFileSync(fileURLToPath(import.meta.url), "utf8").split("/*")[1].split("*/")[0].trim().split("\n").slice(2).join("\n"));
		return values.help ? 0 : 2;
	}
	if (!["650", "700"].includes(values["cd-size"]))
		throw new Error("--cd-size is 650 or 700");
	let maps = await find(positionals);
	if (values.only) {
		const wanted = values.only.toLowerCase().split(","), unknown = wanted.filter(id => !maps.some(map => map.id === id));
		if (unknown.length)
			throw new Error(`not there: ${unknown.join(", ")}`);
		maps = maps.filter(map => wanted.includes(map.id) || map.id === MENUS && !values.maps);
	}
	if (!maps.length)
		throw new Error("no .map files there");
	if (values.list) {
		for (const map of maps) {
			const { kind } = inspect(read({ ...map.file, size: 0x800 }));
			console.log(`${map.id.padEnd(16)} ${title(map.id).padEnd(30)} ${(map.size / 1e6).toFixed(0).padStart(4)} MB  ${
				{ xbox: "to convert", converted: "converted already", pc: "a PC map: no use here" }[kind] || "not an Xbox map"}`);
		}
		return 0;
	}
	const kind = values.maps ? "maps" : values.image ? "image" : "cds", missing = whatIsMissing(maps.map(map => map.id));
	if (kind !== "maps" && missing)
		console.log(missing);
	mkdirSync(values.output, { recursive: true });
	const threads = Number(values.threads) || Math.max(1, Math.min(4, availableParallelism() - 1));
	await turnAll(maps, !values.unpacked, threads);
	const volumes = kind === "maps" ? maps.map(map => ({ file: `${map.id}.map`, parts: [map.data] })) :
		makeVolumes(maps, { game: values.game ? new Uint8Array(readFileSync(values.game)) : null, kind,
			cdSize: values["cd-size"], name: values.name });
	for (const volume of volumes) {
		const path = join(values.output, basename(volume.file));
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
			const bytes = read(file);
			const made = inspect(bytes).kind === "converted" ? { bytes, already: true } :
				await convert(bytes, layouts, zlib, { packed: workerData.packed });
			parentPort.postMessage(made);
		} catch (error) {
			parentPort.postMessage({ error: error.message });
		}
	});
}
