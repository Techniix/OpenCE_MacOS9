#!/usr/bin/env python3
"""A Custom Edition map made of one of your own Xbox maps, to test the converter with.

    python3 port/macos9/tools/xbox_to_custom_edition.py bloodgulch.map -o ce/bloodgulch.map

The converter for Custom Edition maps (converter/custom_edition) wants whole
maps to be tried on, played beside the map they are of. This is the converter
backwards: the tags linked to 0x40440000, the models' vertices plain and in
the model data, the levels' plain in their materials, the bitmaps unswizzled
as tags have them, masks and meters in Halo PC's channels, shaders numbered as
Halo PC's. Some bitmaps and sounds go to a bitmaps.map and sounds.map beside
it, and some sounds become Ogg Vorbis if there is an ffmpeg.

It is for tests alone: only what this port's loaders read is as Custom
Edition's tools would write it. The maps it writes hold the game's data: keep
them to yourself.
"""

import argparse
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

import numpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
import map_swap  # noqa: E402
from tagdefs import TagDefinitions  # noqa: E402

BASE, OLD, ROOM = 0x40440000, map_swap.TAG_BASE, 0x1700000
# (Custom Edition's tags have a longer header: all of them lie 16 bytes on)
DELTA = BASE - OLD + 16
FACES = [0, 2, 1, 3, 4, 5]
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
         130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
         1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
         7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]


class Pointers(map_swap.Swapper):
    """the map walked, and where its pointers are"""

    def __init__(self, path, definitions):
        # (the levels load one where another did: each has its own)
        self.pointers, self.level_pointers = set(), {}
        super().__init__(path, definitions)

    def link(self, element, offset, structure, name, field):
        inside = self.find(element, 1)[0]
        pointers = self.pointers if inside is self.tags else self.level_pointers.setdefault(inside.offset, set())
        pointers.add(element + offset + {map_swap.DATA: 12}.get(field.type, 4))
        super().link(element, offset, structure, name, field)


def vector(packed):
    """rasterizer_geometry.c's, for an array of them"""
    packed = packed.astype(numpy.uint32)
    parts = [(packed << 21).astype(numpy.int32) / 1048576.0, (packed >> 11 << 21).astype(numpy.int32) / 1048576.0,
             (packed >> 22 << 22).astype(numpy.int32) / 2097152.0]
    return numpy.stack([(parts[0] + 1) / 2047, (parts[1] + 1) / 2047, (parts[2] + 1) / 1023], axis=1).astype("<f4")


def model_vertices(raw, nodes):
    rows = numpy.frombuffer(raw, dtype=[("p", "<f4", 3), ("n", "<u4", 3), ("t", "<i2", 2), ("b", "u1", 2), ("w", "<i2")])
    out = numpy.zeros(len(rows), dtype=[("p", "<f4", 3), ("n", "<f4", 9), ("t", "<f4", 2), ("b", "<i2", 2), ("w", "<f4", 2)])
    out["p"] = rows["p"]
    out["n"] = numpy.concatenate([vector(rows["n"][:, index]) for index in range(3)], axis=1)
    out["t"] = (rows["t"] * 2.0 + 1) / 65535
    out["b"] = rows["b"] // 3
    # (a vertex moved by its first node alone: the Xbox's tools left any second one, Halo PC's did not)
    out["b"][:, 1] = numpy.where(out["b"][:, 1] < nodes, out["b"][:, 1], out["b"][:, 0])
    out["w"][:, 0] = (rows["w"] * 2.0 + 1) / 65535
    out["w"][:, 1] = 1 - out["w"][:, 0]
    return out.tobytes()


def level_vertices(raw, count, lit):
    rows = numpy.frombuffer(raw[:count * 32], dtype=[("p", "<f4", 3), ("n", "<u4", 3), ("t", "<f4", 2)])
    out = numpy.zeros(count, dtype=[("p", "<f4", 3), ("n", "<f4", 9), ("t", "<f4", 2)])
    out["p"], out["t"] = rows["p"], rows["t"]
    out["n"] = numpy.concatenate([vector(rows["n"][:, index]) for index in range(3)], axis=1)
    lights = numpy.frombuffer(raw[count * 32:count * 32 + lit * 8], dtype=[("n", "<u4"), ("t", "<i2", 2)])
    more = numpy.zeros(lit, dtype=[("n", "<f4", 3), ("t", "<f4", 2)])
    more["n"], more["t"] = vector(lights["n"]), (lights["t"] * 2.0 + 1) / 65535
    return out.tobytes() + more.tobytes()


def swizzled_places(width, height, depth):
    """each pixel's place in the swizzled order"""
    masks, bit, size = [0, 0, 0], 1, 1
    while size < max(width, height, depth):
        for axis, side in enumerate((width, height, depth)):
            if size < side:
                masks[axis] |= bit
                bit <<= 1
        size <<= 1

    def spread(count, mask):
        places, value = [], 0
        for _ in range(count):
            places.append(value)
            value = (value - mask) & mask
        return numpy.array(places)
    return (spread(depth, masks[2])[:, None, None] | spread(height, masks[1])[None, :, None] |
            spread(width, masks[0])[None, None, :]).reshape(-1)


BITS = {0: 8, 1: 8, 2: 8, 3: 16, 6: 16, 8: 16, 9: 16, 10: 32, 11: 32, 14: 4, 15: 8, 16: 8, 17: 8}


def levels_of(width, height, depth, kind, flags, mipmaps):
    side = max(width, height) // (4 if flags & 2 else 1)
    count = 0 if not flags & 1 or flags & 16 else min(mipmaps, max(side, depth, 1).bit_length() - 1)
    out = []
    for level in range(count + 1):
        w, h, d = max(width >> level, 1), max(height >> level, 1), max(depth >> level, 1)
        stored = (max(w, 4) + 3 & ~3) * (max(h, 4) + 3 & ~3) if flags & 2 else w * h
        out.append((w, h, d, stored * d * BITS[kind] // 8))
    return out


def dxt_pixels(raw, kind, width, height):
    """blue, green, red, alpha"""
    size = 8 if kind == 14 else 16
    blocks = numpy.frombuffer(raw, dtype="u1").reshape(-1, size)
    colors = blocks[:, size - 8:]
    ends = colors[:, :4].copy().view("<u2").astype(int)
    bits = colors[:, 4:].copy().view("<u4")[:, 0].astype(int)
    rgb = numpy.stack([(ends & 31) * 255 // 31, (ends >> 5 & 63) * 255 // 63, (ends >> 11) * 255 // 31], axis=2)
    a, b = rgb[:, 0], rgb[:, 1]
    four = ((ends[:, 0] > ends[:, 1]) | (kind != 14))[:, None]
    palette = numpy.stack([a, b, numpy.where(four, (2 * a + b) // 3, (a + b) // 2), numpy.where(four, (a + 2 * b) // 3, 0)], axis=1)
    alpha = numpy.full((len(blocks), 4), 255)
    alpha[:, 3] = numpy.where(four[:, 0], 255, 0)
    out = numpy.zeros((len(blocks), 16, 4), dtype="u1")
    rows = numpy.arange(len(blocks))
    for index in range(16):
        which = bits >> index * 2 & 3
        out[:, index, :3], out[:, index, 3] = palette[rows, which], alpha[rows, which]
    if kind == 15:
        for index in range(16):
            out[:, index, 3] = (blocks[:, index // 2] >> index % 2 * 4 & 15) * 17
    if kind == 16:
        low, high = blocks[:, 0].astype(int), blocks[:, 1].astype(int)
        table = [low, high] + [numpy.where(low > high, ((7 - i) * low + i * high) // 7,
                                           ((5 - i) * low + i * high) // 5 if i < 5 else (0 if i == 5 else 255)) for i in range(1, 7)]
        table = numpy.stack(table, axis=1)
        places = blocks[:, 2:8].astype(numpy.uint64)
        joined = sum(places[:, index] << numpy.uint64(8 * index) for index in range(6))
        for index in range(16):
            out[:, index, 3] = table[rows, (joined >> numpy.uint64(3 * index) & numpy.uint64(7)).astype(int)]
    w, h = max(width, 4) // 4, max(height, 4) // 4
    return out.reshape(h, w, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(h * 4, w * 4, 4)[:height, :width]


def adpcm_samples(raw, channels):
    out = []
    for start in range(0, len(raw) // (36 * channels) * 36 * channels, 36 * channels):
        heard = numpy.zeros((64, channels), dtype="<i2")
        for channel in range(channels):
            value, step = struct.unpack_from("<hB", raw, start + 4 * channel)
            step = min(step, 88)
            at = 0
            for group in range(8):
                for byte in raw[start + 4 * channels + (group * channels + channel) * 4:][:4]:
                    for nibble in (byte & 15, byte >> 4):
                        size = STEPS[step]
                        change = (size >> 3) + (size >> 2) * (nibble & 1) + (size >> 1) * (nibble >> 1 & 1) + size * (nibble >> 2 & 1)
                        value = max(-32768, min(32767, value - change if nibble & 8 else value + change))
                        step = max(0, min(88, step + [-1, -1, -1, -1, 2, 4, 6, 8][nibble & 7]))
                        heard[at, channel] = value
                        at += 1
        out.append(heard)
    return numpy.concatenate(out).tobytes()


class Builder:
    def __init__(self, path, definitions):
        self.old = Pointers(path, definitions)
        self.definitions = definitions
        self.tags = bytearray(self.old.tags.data.tobytes())
        self.file = bytearray(0x800)
        self.models = bytearray()
        self.strips = bytearray()

    def fields(self, structure):
        return {field.name: field.offset for field in self.definitions.fields(structure)}

    def long(self, address):
        return struct.unpack_from("<I", self.tags, address - OLD)[0]

    def short(self, address):
        return struct.unpack_from("<H", self.tags, address - OLD)[0]

    def put(self, address, value):
        struct.pack_into("<I", self.tags, address - OLD, value & 0xffffffff)

    def put_short(self, address, value):
        struct.pack_into("<H", self.tags, address - OLD, value)

    def add(self, data):
        self.tags += b"\0" * (-len(self.tags) % 16)
        self.tags += data
        return OLD + len(self.tags) - len(data)

    def bytes(self, address, size):
        return bytes(self.tags[address - OLD:address - OLD + size])

    def table(self):
        instances, _, _, count = struct.unpack_from("<4I", self.tags)
        for index in range(count):
            at = instances + index * 32
            yield index, at, self.long(at).to_bytes(4, "big").decode("latin-1"), self.long(at + 20)

    def block(self, address, size):
        count, pointer = self.long(address), self.long(address + 4)
        return [pointer + index * size for index in range(count)]

    def store(self, data):
        self.file += b"\0" * (-len(self.file) % 512)
        self.file += data
        return len(self.file) - len(data)

    # ---------- where things go

    def cut_find(self):
        """the models' buffers, vertices and strips, one piece of the tags: they
        are left out"""
        header = struct.unpack_from("<9I", self.tags)
        ends = [header[5], header[5] + header[4] * 12, header[7] + header[6] * 12]
        for _, _, group, address in self.table():
            if group == "mode":
                for geometry in self.block(address + 0xd0, 0x30):
                    for part in self.block(geometry + 0x24, 0x68):
                        ends.append(self.long(self.long(part + 0x50) + 4) + (self.long(part + 0x48) + 2) * 2)
                        ends.append(self.long(self.long(part + 0x64) + 4) + self.long(part + 0x58) * 32)
        self.cut = min(header[5], header[7]) + 15 & ~15, max(ends) & ~15

    def moved(self, address):
        """an address of the old map's tags, in the new one's"""
        return address + DELTA - (self.cut[1] - self.cut[0] if address >= self.cut[1] else 0)

    # ---------- models

    def model(self, address):
        for geometry in self.block(address + 0xd0, 0x30):
            parts = self.block(geometry + 0x24, 0x68)
            made = b""
            for part in parts:
                triangles, vertices = self.long(part + 0x48), self.long(part + 0x58)
                strip, pointer = self.long(self.long(part + 0x50) + 4), self.long(self.long(part + 0x64) + 4)
                it = bytearray(self.bytes(part, 0x68) + bytes(0x1c))
                struct.pack_into("<HHIII", it, 0x44, 1, 0, triangles, len(self.strips), 0)
                struct.pack_into("<HHIIII", it, 0x54, 4, 0, vertices, 0, 0, len(self.models))
                for field in (0x08, 0x0a):
                    if struct.unpack_from("<H", it, field)[0] >= self.long(address + 0xb8):
                        struct.pack_into("<H", it, field, 0)
                self.strips += self.bytes(strip, (triangles + 2) * 2)
                self.strips += b"\0" * (len(self.strips) % 4)
                self.models += model_vertices(self.bytes(pointer, vertices * 32), self.long(address + 0xb8))
                made += it
            if parts:
                self.old.pointers.add(geometry + 0x28)
                where = self.add(made)
                self.put(geometry + 0x28, where)
                for index in range(len(parts)):
                    for field in (0x24, 0x30, 0x3c):
                        self.old.pointers.discard(parts[index] + field)

    # ---------- levels

    def level(self, region):
        data = bytearray(region.data.tobytes())
        base = region.address
        structure = struct.unpack_from("<I", data)[0]
        pointers = self.old.level_pointers[region.offset]

        def long(address):
            return struct.unpack_from("<I", data, address - base)[0]
        moves = []
        for lightmap in range(long(structure + 0x104)):
            at = long(structure + 0x108) + lightmap * 0x20
            for material in range(long(at + 0x14)):
                it = long(at + 0x18) + material * 0x100
                count, lit = long(it + 0xb4), long(it + 0xc8)
                pointer = long(long(it + 0xc0) + 4)
                bright = long(long(it + 0xd4) + 4) if lit else pointer
                raw = bytes(data[pointer - base:pointer - base + count * 32]) + bytes(data[bright - base:bright - base + lit * 8])
                moves.append((it, level_vertices(raw, count, lit), count, lit))
        for it, vertices, count, lit in moves:
            data += b"\0" * (-len(data) % 16)
            where = base + len(data)
            data += vertices
            struct.pack_into("<HHIIII", data, it + 0xb0 - base, 0, 0, count, 0, 0, 0)
            struct.pack_into("<HHIIII", data, it + 0xc4 - base, 2, 0, lit, 0, 0, 0)
            struct.pack_into("<iIII", data, it + 0xd8 - base, len(vertices), 0, 0, where)
            struct.pack_into("<iIII", data, it + 0xec - base, 0, 0, 0, 0)
            pointers.discard(it + 0xec + 12)
        struct.pack_into("<IIIIII", data, 0, structure, 0, 0, 0, 0, 0x73627370)
        data += b"\0" * (-len(data) % 0x800)
        # (the vertices as they were lie between the header and the structure)
        cut = structure - base - 0x20
        size = len(data) - cut
        size += -size % 0x800
        delta = BASE + ROOM - size - base
        for pointer in [*pointers, base]:
            value = long(pointer)
            if base <= value < base + len(data):
                struct.pack_into("<I", data, pointer - base, value + delta - cut)
            elif OLD <= value < OLD + len(self.tags):
                struct.pack_into("<I", data, pointer - base, self.moved(value))
        data[0x20:0x20 + cut] = b""
        return data.ljust(size, b"\0"), base + delta

    # ---------- bitmaps

    def orders(self):
        """the bitmaps Halo PC keeps in other channels, by tag index: 1 masks, 2 meters"""
        found, plain = {}, set()
        reference = lambda address: self.long(address + 12) & 0xffff
        for _, _, group, address in self.table():
            if group == "soso":
                found[reference(address + 0xbc)] = 1
                plain |= {reference(address + place) for place in (0xa4, 0xdc, 0x164)}
            elif group == "wphi":
                for meter in self.block(address + 0x6c, 0xb4):
                    found[reference(meter + 0x48)] = 2
                plain |= {reference(static + 0x48) for static in self.block(address + 0x60, 0xb4)}
            elif group == "unhi":
                for place in (0x118, 0x208):
                    found[reference(address + place)] = 2
                for panel in self.block(address + 0x3cc, 0x144):
                    found[reference(panel + 0xa0)] = 2
                plain |= {reference(address + place) for place in (0x48, 0xb0, 0x1a0, 0x290, 0x2f8)}
        return {index: order for index, order in found.items() if index not in plain}

    def bitmap(self, address, order):
        width, height, depth, kind, form, flags = struct.unpack("<6H", self.bytes(address + 4, 12))
        mipmaps, offset = self.short(address + 0x14), self.long(address + 0x18)
        levels, faces = levels_of(width, height, depth, form, flags, mipmaps), 6 if kind == 2 else 1
        size = self.long(address + 0x1c)
        raw = self.old.map.data[offset:offset + size].tobytes()
        face_bytes = sum(level[3] for level in levels)
        step = face_bytes + -face_bytes % 128
        out = []
        for index, (w, h, d, stored) in enumerate(levels):
            start = sum(level[3] for level in levels[:index])
            pieces = [None] * faces
            for face in range(faces):
                piece = raw[face * step + start:face * step + start + stored]
                if flags & 16:
                    pitch = width * BITS[form] // 8
                    padded = pitch + -pitch % 64
                    piece = b"".join(raw[row * padded:row * padded + pitch] for row in range(height))
                elif not flags & 2:
                    pixels = numpy.frombuffer(piece, dtype=f"u{BITS[form] // 8}")
                    piece = pixels[swizzled_places(w, h, d)].tobytes()
                if order and form in (10, 11, 14, 15, 16):
                    pixels = dxt_pixels(piece, form, w, h) if flags & 2 else numpy.frombuffer(piece, dtype="u1").reshape(h, w, 4)
                    b, g, r, a = (pixels[..., index] for index in range(4))
                    pixels = numpy.stack([r, g, a, b] if order == 1 else [a, a, a, r], axis=-1)
                    piece = pixels.tobytes()
                pieces[FACES[face] if faces == 6 else 0] = piece
            out += pieces
        # (the Xbox's compressed levels end at one block; Halo PC's go on to one pixel, each a block)
        if flags & 2 and flags & 1:
            for level in range(len(levels), min(mipmaps, max(width, height, depth).bit_length() - 1) + 1):
                out += pieces
        if order and form in (10, 11, 14, 15, 16):
            form, flags = 11, flags & ~2
            self.put_short(address + 0x14, len(levels) - 1)
        data = b"".join(out)
        self.put_short(address + 0x0c, form)
        self.put_short(address + 0x0e, flags & ~0x88)
        self.put(address + 0x1c, len(data))
        return data

    # ---------- the map

    def build(self, resources, ogg):
        bitmaps, sounds = [], []
        self.cut_find()
        orders = self.orders()
        moved = 0
        for index, at, group, address in list(self.table()):
            name = self.name(at)
            if group == "bitm":
                outside = resources and not moved % 3
                moved += 1
                parts = [self.bitmap(it, orders.get(index, 0)) for it in self.block(address + 0x60, 0x30)]
                if not outside:
                    for it, data in zip(self.block(address + 0x60, 0x30), parts):
                        self.put(it + 0x18, self.store(data))
                else:
                    bitmaps.append((index, at, name, address, parts))
            elif group == "snd!":
                outside = resources and not moved % 3
                moved += 1
                parts = []
                channels = 2 if self.short(address + 0x6c) else 1
                for pitch in self.block(address + 0x98, 0x48):
                    for permutation in self.block(pitch + 0x3c, 0x7c):
                        size, offset = self.long(permutation + 0x40), self.long(permutation + 0x48)
                        data = self.old.map.data[offset:offset + size].tobytes()
                        if ogg > 0 and size:
                            rate = "44100" if self.short(address + 6) else "22050"
                            data = subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "s16le", "-ar", rate, "-ac", str(channels), "-i", "-",
                                                   "-c:a", "libvorbis", "-f", "ogg", "-"], input=adpcm_samples(data, channels),
                                                  capture_output=True, check=True).stdout
                            self.put_short(permutation + 0x28, 3)
                            self.put_short(address + 0x6e, 3)
                            ogg -= 1
                        self.put(permutation + 0x40, len(data))
                        parts.append((permutation, data))
                if not outside:
                    for permutation, data in parts:
                        self.put(permutation + 0x48, self.store(data))
                else:
                    sounds.append((index, at, name, address, parts))
            elif group == "mode":
                self.model(address)
                self.put(at, 0x6d6f6432)
            elif group == "sbsp":
                self.put(at + 20, 0)
            elif group in ("swat", "sgla", "smet", "spla"):
                self.put_short(address + 0x24, self.short(address + 0x24) + 1)
        # the levels
        fields = self.fields("Scenario")
        scenario = self.long(struct.unpack_from("<I", self.tags)[0] + (struct.unpack_from("<I", self.tags, 4)[0] & 0xffff) * 32 + 20)
        for reference, region in zip(self.block(scenario + fields["structure bsps"], 0x20), self.old.all[1:]):
            data, address = self.level(region)
            offset = self.store(data)
            struct.pack_into("<3I", self.tags, reference - OLD, offset, len(data), address)
            self.old.pointers.discard(reference + 8)
        model_offset = self.store(bytes(self.models) + bytes(self.strips))
        # the resource maps
        files = {}
        if resources:
            files["bitmaps"] = self.resource(1, bitmaps)
            files["sounds"] = self.resource(2, sounds)
        # every pointer, and the header
        instances, scenario, checksum, count = struct.unpack_from("<4I", self.tags)
        for index in range(count):
            self.old.pointers.add(instances + index * 32 + 16)
            if self.long(instances + index * 32 + 24) != 1 or self.long(instances + index * 32) == 0x736e6421:
                self.old.pointers.add(instances + index * 32 + 20)
        size = len(self.tags)
        for pointer in self.old.pointers:
            if OLD <= pointer < OLD + size and OLD <= self.long(pointer) < OLD + size:
                self.put(pointer, self.moved(self.long(pointer)))
        self.tags[self.cut[0] - OLD:self.cut[1] - OLD] = b""
        self.tags = bytearray(16) + self.tags
        struct.pack_into("<10I", self.tags, 0, instances + DELTA, scenario, checksum, count, 1, model_offset, 1, len(self.models),
                         len(self.models) + len(self.strips), 0x74616773)
        offset = self.store(bytes(self.tags))
        self.file[:0x800] = self.old.map.header[:0x800]
        struct.pack_into("<IiIIII", self.file, 0, 0x68656164, 609, len(self.file), 0, offset, len(self.tags))
        self.file[0x40:0x60] = b"01.00.00.0609".ljust(32, b"\0")
        struct.pack_into("<I", self.file, 0x64, 0)
        return bytes(self.file), files

    def name(self, instance):
        start = self.long(instance + 16) - OLD
        return bytes(self.tags[start:self.tags.index(0, start)]).decode("latin-1")

    def resource(self, kind, tags):
        """a resource map with these tags whole, which leave the map"""
        out, items = bytearray(16), []
        for number, (index, at, name, address, parts) in enumerate(tags):
            blob = bytearray()

            def move(start, size, blob=blob):
                blob += b"\0" * (-len(blob) % 4)
                blob += self.bytes(start, size)
                return len(blob) - size
            if kind == 1:
                move(address, 0x6c)
                for place, size in ((0x54, 0x40), (0x60, 0x30)):
                    elements = self.block(address + place, size)
                    if not elements:
                        continue
                    where = move(elements[0], len(elements) * size)
                    struct.pack_into("<I", blob, place + 4, where)
                    for step, element in enumerate(elements):
                        if size == 0x40 and self.long(element + 0x34):
                            sprites = move(self.long(element + 0x38), self.long(element + 0x34) * 0x20)
                            struct.pack_into("<I", blob, where + step * size + 0x38, sprites)
                        elif size == 0x30:
                            struct.pack_into("<I", blob, where + step * size + 0x18, len(out))
                            blob[where + step * size + 0x0f] |= 1
                            out += parts[step]
                self.put(at + 20, number * 2 + 1)
            else:
                # (the header stays in the map too, and what follows it counts
                # from its end)
                move(address, 0xa4)
                left = list(parts)
                ranges = self.block(address + 0x98, 0x48)
                if ranges:
                    where = move(ranges[0], len(ranges) * 0x48)
                    for step, pitch in enumerate(ranges):
                        permutations = self.block(pitch + 0x3c, 0x7c)
                        if not permutations:
                            continue
                        lists = move(permutations[0], len(permutations) * 0x7c)
                        struct.pack_into("<I", blob, where + step * 0x48 + 0x40, lists - 0xa4)
                        for place in range(len(permutations)):
                            permutation, data = left.pop(0)
                            struct.pack_into("<II", blob, lists + place * 0x7c + 0x44, 1, len(out))
                            for extra in (0x54, 0x68):
                                size = self.long(permutation + extra)
                                struct.pack_into("<I", blob, lists + place * 0x7c + extra + 12,
                                                 move(self.long(permutation + extra + 12), size) - 0xa4 if size else 0)
                            out += data
                    struct.pack_into("<I", blob, 0x9c, where - 0xa4)
            items += [(name + "__pixels", 16, 0), (name, len(out), len(blob))]
            out += blob
            self.put(at + 24, 1)
        names, table = bytearray(), bytearray()
        for name, offset, size in items:
            table += struct.pack("<3I", len(names), size, offset)
            names += name.encode("latin-1") + b"\0"
        struct.pack_into("<4I", out, 0, kind, len(out), len(out) + len(names), len(items))
        return bytes(out + names + table)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("map", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    parser.add_argument("--whole", action="store_true", help="no bitmaps.map and sounds.map: all in the map")
    parser.add_argument("--ogg", type=int, default=12, help="how many sounds' samples to make Ogg Vorbis")
    args = parser.parse_args()
    builder = Builder(args.map, TagDefinitions())
    made, files = builder.build(not args.whole, args.ogg if shutil.which("ffmpeg") else 0)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(made)
    for name, data in files.items():
        (args.output.parent / f"{name}.map").write_bytes(data)
    print(f"{args.output}: {len(made):,} bytes, {', '.join(f'{name}.map {len(data):,}' for name, data in files.items())}")


if __name__ == "__main__":
    main()
