/*
DISC.JS

An Xbox disc's files, read from an image of it: a whole disc's (with the DVD
video that a player shows before the game's part) or only the game's part.
A file is read by the pieces that are needed, whatever its size.

source is { size, read(offset, length) -> Uint8Array }, or a promise of one's.
*/

const SECTOR = 2048;
const MAGIC = "MICROSOFT*XBOX*MEDIA";
/* where the game's part begins: an image of it alone, and whole discs */
const STARTS = [0, 0x18300000, 0x0fd90000, 0x02080000];

const ascii = (bytes, at, size) => String.fromCharCode(...bytes.subarray(at, at + size));

/* where the game's part of an image begins, or -1 */
export async function findDisc(source) {
	for (const start of STARTS) {
		if (start + 33 * SECTOR > source.size)
			continue;
		const volume = await source.read(start + 32 * SECTOR, SECTOR);
		if (ascii(volume, 0, 20) === MAGIC && ascii(volume, 0x7ec, 20) === MAGIC)
			return start;
	}
	return -1;
}

/* every file of the disc: { path, offset, size } */
export async function listDisc(source, start) {
	const volume = await source.read(start + 32 * SECTOR, SECTOR);
	const view = new DataView(volume.buffer, volume.byteOffset);
	const files = [], folders = [["", view.getUint32(20, true), view.getUint32(24, true)]];

	while (folders.length) {
		const [path, sector, size] = folders.pop();
		if (!size)
			continue;
		if (size > 1 << 20 || start + sector * SECTOR + size > source.size)
			throw new Error("The image's list of files is damaged.");
		const table = await source.read(start + sector * SECTOR, size);
		const entries = new DataView(table.buffer, table.byteOffset, table.byteLength);
		/* (a tree by name: each entry has where those before and after it are) */
		const seen = new Set(), left = [0];
		while (left.length) {
			const at = left.pop() * 4;
			if (seen.has(at) || at + 14 > size)
				continue;
			seen.add(at);
			const before = entries.getUint16(at, true), after = entries.getUint16(at + 2, true);
			if (before === 0xffff)
				continue;
			const length = table[at + 13], name = ascii(table, at + 14, length);
			const first = entries.getUint32(at + 4, true), bytes = entries.getUint32(at + 8, true);
			if (before)
				left.push(before);
			if (after)
				left.push(after);
			if (table[at + 12] & 0x10)
				folders.push([`${path}${name}/`, first, bytes]);
			else if (name && start + first * SECTOR + bytes <= source.size)
				files.push({ path: path + name, offset: start + first * SECTOR, size: bytes });
		}
	}
	return files;
}
