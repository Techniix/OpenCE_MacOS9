/*
ZLIB.JS

The browser's own zlib (Node has the same streams).
*/

async function through(stream, bytes, wanted) {
	const writer = stream.writable.getWriter(), reader = stream.readable.getReader();
	const parts = [];
	let size = 0, failed;

	/* (a disc's map is padded with zeros after its stream, which the
	browser's calls an error. Without them the stream may lack the end of its
	checksum, an error too, but only after all of it has come out) */
	if (wanted) {
		let end = bytes.length;
		while (end && !bytes[end - 1])
			end--;
		bytes = bytes.subarray(0, end);
	}
	writer.write(bytes).catch(() => {});
	writer.close().catch(() => {});
	try {
		for (;;) {
			const { done, value } = await reader.read();
			if (done)
				break;
			parts.push(value);
			size += value.length;
			if (wanted && size >= wanted) {
				reader.cancel().catch(() => {});
				break;
			}
		}
	} catch (error) {
		failed = error;
	}
	if (failed && !(wanted && size >= wanted))
		throw failed;
	const out = new Uint8Array(size);
	let at = 0;
	for (const part of parts) {
		out.set(part, at);
		at += part.length;
	}
	return out;
}

export const zlib = {
	inflate: (bytes, size) => through(new DecompressionStream("deflate"), bytes, size),
	deflate: bytes => through(new CompressionStream("deflate"), bytes),
};
