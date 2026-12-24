#!/usr/bin/env python3
"""An Xbox map's numbers turned big-endian, for the PowerPC build.

    python3 port/macos9/tools/map_swap.py bloodgulch.map -o big/bloodgulch.map
    python3 port/macos9/tools/map_swap.py --check maps/*.map

The game reads a map's structures where they are loaded, as its own. This
turns every number in them round and moves nothing: each structure, pointer
(its value) and file offset stays as it was, so the game's loader, its
validator and its relocation work on the result as they do on the original.

How: every structure the tags reach is walked with its layout (tagdefs.py),
and each byte is given a part in one number (or in none: text, padding, bytes).
Only then is anything written, so that data reached twice is turned once, and
data reached in two ways that disagree is an error, not a wrong map. Turning
the result again gives the original.

What stays as the file has it, for the code that reads it to know:
- the pixels of bitmaps and the samples of sounds (not in the tags);
- the event headers of recorded animations (a byte of two bitfields).

The report (--check) counts what was not understood: bytes no structure
reaches, and padding that is not zero.
"""

import argparse
import struct
import sys
import zlib
from collections import Counter
from pathlib import Path

import numpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tagdefs import BLOCK, DATA, REFERENCE, TagDefinitions  # noqa: E402

HEADER_SIZE = 0x800
TAG_BASE = 0x803A6000
# cache_files.c's structures: all longs
TAG_HEADER_SIZE, INSTANCE_SIZE, BSP_HEADER_SIZE, BUFFER_SIZE = 0x24, 0x20, 0x18, 12
# struct cache_file_header's longs
HEADER_LONGS = (0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x64, 0x7FC)
SBSP, SCNR = 0x73627370, 0x73636E72

# what a byte is: not reached, padding, a byte by itself, or byte n of a
# number of two or four
UNKNOWN, PAD, BYTE, SHORT, LONG = 0, 1, 2, 4, 8

# struct data_array's fields' sizes, and hs_type_sizes (hs.c) from
# _hs_unparsed. (Two bytes before the signature align it.)
DATA_ARRAY = [1] * 32 + [2, 2, 1, 1] + [1] * 2 + [4, 2, 2, 2, 2, 4]
assert sum(DATA_ARRAY) == 0x38
HS_TYPE_SIZES = [0, 0, 0, 0, 0, 1, 4, 2, 4, 4, 4, 2, 2, 2, 2, 2, 2, 4, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 4, 4,
                 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2]
HS_PRIMITIVE, HS_GLOBAL = 1, 4

# rasterizer_geometry.h's vertex types' vertices, as numbers
VERTICES = {
    0: [4] * 14, 1: [4] * 8, 2: [4] * 5, 3: [4, 2, 2],
    4: [4] * 14 + [2, 2] + [4] * 2, 5: [4] * 6 + [2, 2, 1, 1, 2],
}


class MapError(ValueError):
    pass


def kinds(numbers):
    """each byte's part, for numbers of these sizes one after another"""
    parts = {1: [BYTE], 2: [SHORT, SHORT + 1], 4: [LONG, LONG + 1, LONG + 2, LONG + 3]}
    return numpy.array([part for size in numbers for part in parts[size]], dtype=numpy.uint8)


def turned(data, parts):
    """data with its numbers turned round"""
    out = data.copy()
    for first, size in ((SHORT, 2), (LONG, 4)):
        places = numpy.flatnonzero(parts == first)
        for byte in range(size):
            out[places + byte] = data[places + size - 1 - byte]
    return out


class Region:
    """bytes of the file at the address the game loads them to"""

    def __init__(self, name, address, offset, data):
        self.name, self.address, self.offset, self.data = name, address, offset, data
        self.parts = numpy.zeros(len(data), dtype=numpy.uint8)


class Map:
    def __init__(self, path):
        raw = Path(path).read_bytes()
        if raw[:4] == b"head":
            raise MapError("this map is big-endian already")
        if len(raw) < HEADER_SIZE or raw[:4] != b"daeh" or raw[0x7FC:0x800] != b"toof":
            raise MapError("not an Xbox map")
        version, length = struct.unpack_from("<2I", raw, 4)
        if version != 5:
            raise MapError(f"a map of version {version}, not the Xbox's 5")
        self.header = raw[:HEADER_SIZE]
        # (the retail disc's maps are a zlib stream after the header)
        try:
            unpacked = zlib.decompressobj().decompress(raw[HEADER_SIZE:])
            self.packed = True
        except zlib.error:
            unpacked, self.packed = raw[HEADER_SIZE:], False
        self.data = numpy.frombuffer(self.header + unpacked, dtype=numpy.uint8)
        if len(self.data) < length:
            raise MapError(f"the map is cut short ({len(self.data)} bytes of {length})")
        self.name = self.header[0x20:0x40].split(b"\0")[0].decode("latin-1")

    def region(self, name, address, offset, size):
        if offset < HEADER_SIZE or size < 0 or offset + size > len(self.data):
            raise MapError(f"{name} is outside the file")
        return Region(name, address, offset, self.data[offset:offset + size])


class Swapper:
    def __init__(self, path, definitions):
        self.map, self.definitions = Map(path), definitions
        self.problems, self.padding = Counter(), Counter()
        self.templates, self.visited = {}, set()
        offset, size = struct.unpack_from("<2I", self.map.header, 0x10)
        self.tags = self.map.region("tags", TAG_BASE, offset, size)
        self.bsps, self.regions, self.all = [], [self.tags], [self.tags]
        self.walk()

    # ---------- memory

    def find(self, address, size):
        for region in self.regions:
            offset = address - region.address
            if 0 <= offset and offset + size <= len(region.data):
                return region, offset
        return None, 0

    def read(self, form, address):
        size = struct.calcsize("<" + form)
        region, offset = self.find(address, size)
        if region is None:
            raise MapError(f"{size} bytes at {address:#x} are outside the tags")
        return struct.unpack_from("<" + form, region.data, offset)

    def mark(self, address, template, count, what):
        """gives count elements of template's bytes their parts"""
        size = len(template) * count
        region, offset = self.find(address, size)
        if region is None:
            self.problems[f"{what}: outside the tags"] += 1
            return False
        old = region.parts[offset:offset + size]
        new = numpy.tile(template, count)
        # (padding gives way to whatever another structure says is there)
        free, soft = old <= PAD, new <= PAD
        if numpy.any(~free & ~soft & (old != new)):
            self.problems[f"{what}: read in two ways that disagree"] += 1
            return False
        region.parts[offset:offset + size] = numpy.where(free & (new != UNKNOWN), numpy.maximum(old, new), old)
        return True

    def numbers(self, address, sizes, count, what):
        return self.mark(address, kinds(sizes), count, what)

    def text(self, address, what):
        region, offset = self.find(address, 1)
        if region is None:
            self.problems[f"{what}: outside the tags"] += 1
            return
        end = offset
        while end < len(region.data) and region.data[end]:
            end += 1
        self.numbers(address, [1], min(end + 1, len(region.data)) - offset, what)

    # ---------- structures

    def template(self, structure):
        """(its bytes' parts, its pads, its fields that lead elsewhere)"""
        if structure not in self.templates:
            parts = numpy.zeros(self.definitions.size(structure), dtype=numpy.uint8)
            pads, links = [], []
            for offset, name, field in self.definitions.flat(structure):
                if field.type == "pad":
                    parts[offset:offset + field.size] = PAD
                    pads.append((offset, field.size))
                    continue
                parts[offset:offset + field.size] = kinds([field.number] * (field.size // field.number))
                if field.type in (BLOCK, DATA, REFERENCE):
                    links.append((offset, name, field))
            self.templates[structure] = parts, pads, links
        return self.templates[structure]

    def structures(self, address, structure, count):
        if count <= 0 or (address, structure, count) in self.visited:
            return
        self.visited.add((address, structure, count))
        parts, pads, links = self.template(structure)
        size = len(parts)
        if structure == "ScenarioScriptNode":
            raise MapError("script nodes are read by scripts()")
        if not self.mark(address, parts, count, structure):
            return
        region, start = self.find(address, size * count)
        rows = region.data[start:start + size * count].reshape(count, size)
        for offset, width in pads:
            used = numpy.count_nonzero(rows[:, offset:offset + width].any(axis=1))
            if used:
                self.padding[f"{structure} +{offset:#x} ({width} bytes)"] += int(used)
        special = getattr(self, "in_" + structure, None)
        for index in range(count if links or special else 0):
            element = address + index * size
            for offset, name, field in links:
                self.link(element, offset, structure, name, field)
            if special:
                special(element)

    def link(self, element, offset, structure, name, field):
        what = f"{structure}.{name}"
        if field.type == BLOCK:
            count, pointer = self.read("iI", element + offset)
            if count > 0:
                self.structures(pointer, field.structure, count)
        elif field.type == REFERENCE:
            _, pointer, _, _ = self.read("IIiI", element + offset)
            if pointer:
                self.text(pointer, what)
        else:
            size, _, _, pointer, _ = self.read("iIIII", element + offset)
            reader = self.DATA_READERS.get(what)
            if reader is None:
                raise MapError(f"no reader for {what}")
            if size > 0 and reader != "elsewhere":
                if isinstance(reader, int):
                    self.numbers(pointer, [reader], size // reader, what)
                    self.numbers(pointer + size // reader * reader, [1], size % reader, what)
                else:
                    getattr(self, reader)(element, pointer, size, what)

    # ---------- data the structures only point to
    # ("elsewhere": in the file, not the tags, or not in a map at all)

    DATA_READERS = {
        "Bitmap.compressed color plate data": "elsewhere",
        "Bitmap.processed pixel data": "elsewhere",
        "SoundPermutation.samples": "elsewhere",
        "SoundPermutation.mouth data": 1,
        "SoundPermutation.subtitle data": 1,
        "Font.pixels": 1,
        "HUDMessageText.text data": 2,
        "InputDeviceDefaults.device id": 1,
        "InputDeviceDefaults.profile": 1,
        "Meter.encoded stencil": 1,
        "StringListString.string": 1,
        "UnicodeStringListString.string": 2,
        "ScenarioEditorComment.comment": 1,
        "ScenarioSourceFile.source": 1,
        "Scenario.editor scenario data": 1,
        "Scenario.script string data": 1,
        "Scenario.script syntax data": "scripts",
        "ScenarioRecordedAnimation.recorded animation event stream": "recording",
        "ModelAnimationsAnimation.frame info": 4,
        "ModelAnimationsAnimation.default data": "animation_defaults",
        "ModelAnimationsAnimation.frame data": "animation_frames",
        "ScenarioStructureBSP.cluster data": 4,
        "ScenarioStructureBSP.sound pas data": 1,
        "ScenarioStructureBSPMaterial.uncompressed vertices": 4,
        "ScenarioStructureBSPMaterial.compressed vertices": "material_vertices",
    }

    def scripts(self, element, pointer, size, what):
        """a data_array of hs_syntax_nodes, saved whole. A node's value is as
        its type is stored: a short at the value's first bytes, a boolean its
        first byte; the index of a global or of a node is a long"""
        self.numbers(pointer, DATA_ARRAY, 1, what)
        count = (size - 0x38) // 0x14
        flags_and_types = {}
        region, start = self.find(pointer + 0x38, count * 0x14)
        if region is None:
            return
        nodes = region.data[start:start + count * 0x14].reshape(count, 0x14)
        types = nodes[:, 4].astype(int) | nodes[:, 5].astype(int) << 8
        flags = nodes[:, 6]
        used = nodes[:, 0:2].any(axis=1)
        for index in range(count):
            width = 4
            if used[index] and flags[index] & HS_PRIMITIVE and not flags[index] & HS_GLOBAL and \
                    types[index] < len(HS_TYPE_SIZES):
                width = HS_TYPE_SIZES[types[index]] or 4
            flags_and_types.setdefault(width, []).append(index)
        rows = region.parts[start:start + count * 0x14].reshape(count, 0x14)
        for width, indices in flags_and_types.items():
            rows[indices] = kinds([2, 2, 2, 2, 4, 4] + {4: [4], 2: [2, 1, 1], 1: [1] * 4}[width])

    def recording(self, element, pointer, size, what):
        """recorded_animation_playback.c and _v1.c: a unit control, version 4's
        yaws and pitches (struct animation_playback_controller), then events
        to the one that ends them"""
        version, _, control_version = self.read("3B", element + 0x20)
        sizes = [1, 1, 2, 2, 2] + [4] * 11
        for extra in ([4], [2], [2])[:min(max(control_version, 1), 4) - 1]:
            sizes += extra
        if version == 4:
            sizes += [2] * 6
        end = pointer + size
        if not 1 <= version <= 4 or size < sum(sizes):
            self.problems[f"{what}: version {version}, {size} bytes"] += 1
            return
        self.numbers(pointer, sizes, 1, what)
        at = pointer + sum(sizes)
        ended = False
        while not ended and at < end:
            if version == 4:
                header, = self.read("B", at)
                kind = header >> 2
                sizes = [1] + [[], [], [1], [2]][header & 3]
                if kind == 2 or kind == 3:
                    sizes += [1]
                elif kind == 4 or kind == 5:
                    sizes += [2]
                elif kind == 6:
                    sizes += [4, 4]
                elif 7 <= kind <= 14:
                    sizes += [1, 1]
                elif 15 <= kind <= 22:
                    sizes += [2, 2]
            else:
                kind, _ = self.read("hH", at)
                sizes = [2, 2]
                if kind == 2 or kind == 3:
                    sizes += [1, 1]
                elif kind == 4 or kind == 5:
                    sizes += [2]
                elif kind == 6 or 16 <= kind <= 22:
                    sizes += [4, 4]
                elif 9 <= kind <= 15:
                    sizes += [4, 4, 4]
            if not 0 <= kind <= 22 or at + sum(sizes) > end:
                self.problems[f"{what}: an event the game does not have"] += 1
                return
            self.numbers(at, sizes, 1, what)
            at += sum(sizes)
            ended = kind == 1
        if at < end:
            self.mark(at, numpy.array([PAD], dtype=numpy.uint8), end - at, what)

    def animation(self, element):
        fields = {field.name: field.offset for field in self.definitions.fields("ModelAnimationsAnimation")}
        frames, = self.read("H", element + fields["frame count"])
        nodes, = self.read("H", element + fields["node count"])
        flags, = self.read("H", element + fields["flags"])
        compressed, = self.read("I", element + fields["offset to compressed data"])
        moving = {}
        for channel, name in (("rotation", "node rotation flag data"), ("translation", "node transform flag data"),
                              ("scale", "node scale flag data")):
            low, high = self.read("2I", element + fields[name])
            moving[channel] = [(low | high << 32) >> node & 1 for node in range(min(nodes, 64))]
        return frames, flags & 1, compressed, moving

    @staticmethod
    def pose(moving, wanted):
        """model_animations.c: node by node, a rotation of four shorts, a
        translation of three reals and a scale, those that move or those that
        do not"""
        sizes = []
        for rotation, translation, scale in zip(moving["rotation"], moving["translation"], moving["scale"]):
            sizes += [2] * 4 * (rotation == wanted) + [4] * 3 * (translation == wanted) + [4] * (scale == wanted)
        return sizes

    def animation_defaults(self, element, pointer, size, what):
        frames, compressed, _, moving = self.animation(element)
        sizes = self.pose(moving, 0)
        if sum(sizes) != size:
            self.problems[f"{what}: {'compressed, ' if compressed else ''}not one pose"] += 1
            return
        self.numbers(pointer, sizes, 1, what)

    def animation_frames(self, element, pointer, size, what):
        frames, compressed, at, moving = self.animation(element)
        plain = at if compressed else size
        sizes = self.pose(moving, 1)
        if plain and sum(sizes) * frames != plain:
            self.problems[f"{what}: not {frames} frames"] += 1
            return
        if plain and sizes:
            self.numbers(pointer, sizes, frames, what)
        if compressed:
            self.keyframes(pointer + at, size - at, moving, what)

    def keyframes(self, pointer, size, moving, what):
        """compressed frames: eleven offsets, the rotations' keyframe lists
        (longs), then what the offsets lead to, in their order"""
        offsets = self.read("11i", pointer)
        contents = [2, 2, 2, 4, 2, 4, 4, 4, 2, 4, 4]
        self.numbers(pointer, [4], 11, what)
        self.numbers(pointer + 44, [4], sum(moving["rotation"]), what)
        places = sorted((offset, number) for offset, number in zip(offsets, contents) if 0 < offset < size)
        for (start, number), stop in zip(places, [offset for offset, _ in places[1:]] + [size]):
            if stop > start:
                self.numbers(pointer + start, [number], (stop - start) // number, what)

    # ---------- what the tags' layouts leave to the game

    def buffer(self, pointer):
        """a D3DVertexBuffer's or D3DIndexBuffer's data's address, or None"""
        if not pointer or self.find(pointer, BUFFER_SIZE)[0] is None:
            return None
        address = self.read("3I", pointer)[1]
        return address if self.find(address, 1)[0] else None

    def in_ModelGeometryPart(self, element):
        """a part's strip and vertices, through its D3D buffers"""
        fields = {field.name: field.offset for field in self.definitions.fields("ModelGeometryPart")}
        kind, _, count, _, strip = self.read("2H3I", element + fields["triangle buffer type"])
        indices = self.buffer(strip)
        if indices:
            self.numbers(indices, [2], count + 2 if kind == 1 else count * 3, "a model's strip")
        kind, _, count, _, _, vertices = self.read("2H4I", element + fields["vertex type"])
        self.vertices(self.buffer(vertices), kind, count, "a model's vertices")

    def vertices(self, address, kind, count, what):
        if not address:
            return
        if kind not in VERTICES:
            self.problems[f"{what}: of type {kind}"] += 1
            return
        self.numbers(address, VERTICES[kind], count, what)

    def material_buffers(self, element):
        fields = {field.name: field.offset for field in self.definitions.fields("ScenarioStructureBSPMaterial")}
        for name in ("rendered", "lightmap"):
            yield self.read("2H4I", element + fields[f"{name} vertices type"])

    def in_ScenarioStructureBSPMaterial(self, element):
        for kind, _, count, _, _, vertices in self.material_buffers(element):
            self.vertices(self.buffer(vertices), kind, count, "a level's vertices")

    def material_vertices(self, element, pointer, size, what):
        """a material's compressed vertices: the rendered, then the lightmap's"""
        at = 0
        for (_, _, count, _, _, _), kind in zip(self.material_buffers(element), (1, 3)):
            length = sum(VERTICES[kind]) * count
            if at + length > size:
                self.problems[f"{what}: {size} bytes are too few"] += 1
                return
            self.vertices(pointer + at, kind, count, what)
            at += length


    # ---------- the map

    def header(self, address, size, what):
        """the tags' or a structure bsp's header's vertex and index buffers"""
        self.numbers(address, [4], size // 4, what)
        first = address + (0x10 if size == TAG_HEADER_SIZE else 0x04)
        for place in (first, first + 8):
            count, buffers = self.read("2I", place)
            if count:
                self.numbers(buffers, [4], BUFFER_SIZE // 4 * count, f"{what}'s buffers")

    def walk(self):
        self.header(TAG_BASE, TAG_HEADER_SIZE, "the tags' header")
        instances, scenario, _, count = self.read("4I", TAG_BASE)
        if self.read("I", TAG_BASE + 0x20)[0] != 0x74616773:
            raise MapError("the tags have no header")
        self.numbers(instances, [4], INSTANCE_SIZE // 4 * count, "the tags' table")
        table = [self.read("8I", instances + index * INSTANCE_SIZE) for index in range(count)]
        self.groups = Counter()
        for group, _, _, _, name, address, _, _ in table:
            if name:
                self.text(name, "a tag's name")
            structure = self.definitions.groups.get(group)
            self.groups[group.to_bytes(4, "big").decode("latin-1")] += 1
            if structure is None:
                self.problems[f"a tag of an unknown group, {group.to_bytes(4, 'big')!r}"] += 1
            elif address and group != SBSP:
                self.structures(address, structure, 1)
        scenario = table[scenario & 0xFFFF]
        if scenario[0] != SCNR:
            raise MapError("the map has no scenario")
        block, = (field for field in self.definitions.fields("Scenario") if field.structure == "ScenarioBSP")
        bsp_count, references = self.read("2I", scenario[5] + block.offset)
        for index in range(bsp_count):
            offset, size, address = self.read("3I", references + index * self.definitions.size("ScenarioBSP"))
            region = self.map.region(f"structure bsp {index}", address, offset, size)
            # (each loads where the last did: with the tags, but without the
            # other bsps)
            self.regions = [self.tags, region]
            self.visited = {entry for entry in self.visited if self.tags.address <= entry[0] <
                            self.tags.address + len(self.tags.data)}
            self.all.append(region)
            self.header(address, BSP_HEADER_SIZE, region.name)
            if self.read("I", address + 0x14)[0] != SBSP:
                raise MapError(f"{region.name} has no header")
            self.structures(self.read("I", address)[0], "ScenarioStructureBSP", 1)
        self.regions = [self.tags]

    def unknown(self):
        """bytes that nothing reached and are not zero, by region, in runs"""
        for region in self.all:
            places = numpy.flatnonzero((region.parts == UNKNOWN) & (region.data != 0))
            if len(places):
                starts = places[numpy.concatenate(([True], numpy.diff(places) > 16))]
                yield region, len(places), [region.address + int(start) for start in starts]

    def output(self):
        data = self.map.data.copy()
        for region in self.all:
            data[region.offset:region.offset + len(region.data)] = turned(region.data, region.parts)
        for offset in HEADER_LONGS:
            data[offset:offset + 4] = data[offset:offset + 4][::-1].copy()
        # (byte 0x60: the scenario's type, a short)
        data[0x60:0x62] = data[0x60:0x62][::-1].copy()
        out = data.tobytes()
        if not self.map.packed:
            return out
        body = zlib.compress(out[HEADER_SIZE:], 9)
        return out[:HEADER_SIZE] + body + b"\0" * (-(HEADER_SIZE + len(body)) % 0x1000)

    def report(self, detail):
        known = sum(int(numpy.count_nonzero(region.parts)) for region in self.all)
        total = sum(len(region.parts) for region in self.all)
        lines = [f"{self.map.name}: {sum(self.groups.values())} tags, {len(self.all) - 1} structure bsps, "
                 f"{known:,} of {total:,} bytes understood"]
        lines += [f"  WRONG {what} ({times} times)" for what, times in self.problems.most_common()]
        for region, count, starts in self.unknown():
            shown = " ".join(f"{start:#x}" for start in starts[:8 if not detail else None])
            lines.append(f"  not reached: {count:,} bytes of the {region.name} in {len(starts)} places: {shown}")
        for what, times in self.padding.most_common(None if detail else 12):
            lines.append(f"  padding in use: {what}, {times} times")
        return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("maps", nargs="+", type=Path)
    parser.add_argument("-o", "--output", type=Path, help="the file to write, or a folder for several maps")
    parser.add_argument("--check", action="store_true", help="only report")
    parser.add_argument("--detail", action="store_true", help="report everything not understood")
    args = parser.parse_args()
    if not args.check and args.output is None:
        parser.error("say where to write (-o), or --check")
    definitions, failed = TagDefinitions(), 0
    for path in args.maps:
        try:
            swapper = Swapper(path, definitions)
        except (MapError, OSError) as error:
            print(f"{path}: {error}")
            failed = 1
            continue
        print(swapper.report(args.detail))
        failed |= bool(swapper.problems)
        if args.check or swapper.problems:
            continue
        target = args.output / path.name if len(args.maps) > 1 or args.output.is_dir() else args.output
        if target.resolve() == path.resolve():
            parser.error("the output is the map itself")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(swapper.output())
    return failed


if __name__ == "__main__":
    sys.exit(main())
