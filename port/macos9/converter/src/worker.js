/*
WORKER.JS

A map turned in a thread of its own: the page stays awake.
*/

import { convert, inspect } from "./convert.js";
import { convertCustomEdition } from "./custom_edition.js";
import { zlib } from "./zlib.js";

export function work(layouts, wasm) {
	const files = new FileReaderSync();
	/* (a map of hundreds of megabytes is read a piece at a time) */
	const source = file => file && { size: file.size, read: (offset, size) => new Uint8Array(files.readAsArrayBuffer(file.slice(offset, offset + size))) };

	onmessage = async ({ data: { job, file, packed, custom } }) => {
		const note = step => postMessage({ job, step });
		try {
			note("read");
			if (custom) {
				const { bytes, ...about } = convertCustomEdition({ map: source(file), bitmaps: source(custom.bitmaps),
					sounds: source(custom.sounds), loc: source(custom.loc) }, wasm, layouts, { side: custom.side,
					progress: part => postMessage({ job, step: "custom", part }) });
				postMessage({ job, done: about, data: new Blob([bytes]) });
				return;
			}
			const bytes = new Uint8Array(await file.arrayBuffer());
			const result = inspect(bytes).kind === "converted" ? { name: "", bytes, already: true } :
				await convert(bytes, layouts, zlib, { packed, note });
			const { bytes: made, ...about } = result;
			postMessage({ job, done: about, data: new Blob([made]) });
		} catch (error) {
			postMessage({ job, error: error.message || String(error) });
		}
	};
}
