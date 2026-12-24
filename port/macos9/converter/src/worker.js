/*
WORKER.JS

A map turned in a thread of its own: the page stays awake.
*/

import { convert, inspect } from "./convert.js";
import { zlib } from "./zlib.js";

export function work(layouts) {
	onmessage = async ({ data: { job, file, packed } }) => {
		const note = step => postMessage({ job, step });
		try {
			note("read");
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
