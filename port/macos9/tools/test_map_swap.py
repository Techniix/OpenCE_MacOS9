#!/usr/bin/env python3
"""Checks map_swap.py on maps made for it: no game data is needed.

    python3 port/macos9/tools/test_map_swap.py [--runs 5] [--seed 1] [--no-bench]

Each run makes an Xbox map with a tag of every group, every number random,
every block with elements, two structure bsps, scripts, recorded and
compressed animations and geometry, and remembers each number it wrote and
where. Then:
- every number, read big-endian from the converted map, is the one written;
- every other byte is where it was;
- converting twice gives the original;
- the game's own validator says the same of the map on x86 and of the
  converted one on PowerPC (bench.py): each count, index, enum and string it
  reads, and each correction it makes, the same.
"""

import argparse
import random
import struct
import sys
import tempfile
import zlib
from pathlib import Path

import numpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench  # noqa: E402
import map_swap  # noqa: E402
from tagdefs import BLOCK, DATA, REFERENCE, TagDefinitions  # noqa: E402

BSP_ADDRESS = map_swap.TAG_BASE + 0x1000000
FORMS = {1: "B", 2: "H", 4: "I"}


class Memory:
    """a region being made, and the numbers in it"""

    def __init__(self, address):
        self.address, self.data, self.written = address, bytearray(), []

    def allot(self, size, align=4):
        self.data += b"\0" * (-len(self.data) % align)
        offset = len(self.data)
        self.data += b"\0" * size
        return self.address + offset

    def put(self, address, size, value):
        offset = address - self.address
        struct.pack_into("<" + FORMS[size], self.data, offset, value & (1 << size * 8) - 1)
        self.written.append((offset, size))

    def fill(self, address, sizes, random_source):
        for size in sizes:
            self.put(address, size, random_source.getrandbits(size * 8))
            address += size
        return address


class Maker:
    def __init__(self, seed, definitions):
        self.random, self.definitions = random.Random(seed), definitions
        self.tags = Memory(map_swap.TAG_BASE)
        self.memory = self.tags
        self.buffers = {0: [], 1: []}
        self.depth = 0

    def blob(self, sizes):
        address = self.memory.allot(sum(sizes), 16)
        self.memory.fill(address, sizes, self.random)
        return address

    def string(self, text):
        address = self.memory.allot(len(text) + 1, 1)
        for index, byte in enumerate(text.encode() + b"\0"):
            self.memory.put(address + index, 1, byte)
        return address

    # ---------- structures

    def structure(self, address, name):
        """fills one element with numbers, and what it leads to"""
        data = {}
        for offset, label, field in self.definitions.flat(name):
            at = address + offset
            if field.type == "pad":
                continue
            if field.type == BLOCK:
                count = 0 if field.structure is None or self.depth > 6 else self.random.choice((1, 1, 2, 3))
                if name == "Scenario" and field.structure == "ScenarioBSP":
                    self.bsp_block, count = at, 0
                pointer = self.block(field.structure, count) if count else 0
                self.numbers(at, (count, pointer, 0))
            elif field.type == REFERENCE:
                index = self.random.randrange(len(self.groups))
                self.numbers(at, (self.groups[index], self.names[index], 0, self.datum(index)))
            elif field.type == DATA:
                data[f"{name}.{label}"] = at
            elif field.type == "TagString":
                for index, byte in enumerate(b"name%d" % self.random.randrange(1000)):
                    self.memory.put(at + index, 1, byte)
            elif field.type == "TagID":
                self.numbers(at, (self.datum(self.random.randrange(len(self.groups))),))
            elif field.type in ("float", "Angle", "Fraction") or field.size > 4 and field.number == 4:
                for place in range(at, at + field.size, 4):
                    value, = struct.unpack("<I", struct.pack("<f", self.random.uniform(-4, 4)))
                    self.memory.put(place, 4, value)
            else:
                for place in range(at, at + field.size, field.number):
                    # (small, as indices and enums are; now and then any)
                    any_value = self.random.random() < 0.1
                    self.memory.put(place, field.number, self.random.getrandbits(field.number * 8) if any_value else
                                    self.random.choice((0, 0, 0, 1, 2, -1)))
        special = getattr(self, "in_" + name, None)
        if special:
            special(address)
        for label, at in data.items():
            size, pointer = self.data(label, address)
            self.numbers(at, (size, 0, 0, pointer, 0))

    def numbers(self, address, values):
        for index, value in enumerate(values):
            self.memory.put(address + index * 4, 4, value)

    def block(self, name, count):
        size = self.definitions.size(name)
        address = self.memory.allot(size * count, 16)
        self.depth += 1
        for index in range(count):
            self.structure(address + index * size, name)
        self.depth -= 1
        return address

    def datum(self, index):
        return 0xE1740000 + (index << 16) + index & 0xFFFFFFFF

    def offsets(self, name):
        return {field.name: field.offset for field in self.definitions.fields(name)}

    # ---------- data

    def data(self, label, element):
        reader = map_swap.Swapper.DATA_READERS[label]
        if reader == "elsewhere":
            return (0, 0)
        if isinstance(reader, int):
            sizes = [reader] * self.random.randrange(1, 12)
            return sum(sizes), self.blob(sizes)
        return getattr(self, reader)(element)

    def scripts(self, element):
        nodes = 40
        address = self.memory.allot(0x38 + nodes * 0x14, 16)
        at = self.memory.fill(address, map_swap.DATA_ARRAY, self.random)
        for index in range(nodes):
            kind = self.random.randrange(len(map_swap.HS_TYPE_SIZES))
            flags = self.random.randrange(8)
            for size, value in ((2, index + 1), (2, kind), (2, kind), (2, flags), (4, self.random.getrandbits(32)),
                                (4, self.random.getrandbits(16))):
                self.memory.put(at, size, value)
                at += size
            width = map_swap.HS_TYPE_SIZES[kind] if flags & 5 == 1 else 4
            self.memory.fill(at, {0: [4], 1: [1] * 4, 2: [2, 1, 1], 4: [4]}[width], self.random)
            at += 4
        return 0x38 + nodes * 0x14, address

    def recording(self, element):
        version, control = self.random.randrange(1, 5), self.random.randrange(1, 5)
        self.memory.put(element + 0x20, 1, version)
        self.memory.put(element + 0x22, 1, control)
        sizes, values = [1, 1, 2, 2, 2] + [4] * 11, {}
        for extra in ([4], [2], [2])[:control - 1]:
            sizes += extra
        if version == 4:
            sizes += [2] * 6
        kinds = [self.random.choice([2, 3, 4, 5, 6, *range(7, 23)] if version == 4 else
                                    [2, 3, 4, 5, 6, *range(9, 23)]) for _ in range(12)] + [1]
        for kind in kinds:
            if version == 4:
                delta = self.random.randrange(4)
                values[len(sizes)] = kind << 2 | delta
                sizes += [1] + [[], [], [1], [2]][delta]
                sizes += {1: [], 2: [1], 3: [1], 4: [2], 5: [2], 6: [4, 4]}.get(kind, [1, 1] if kind < 15 else [2, 2])
            else:
                values[len(sizes)] = kind
                sizes += [2, 2] + {1: [], 2: [1, 1], 3: [1, 1], 4: [2], 5: [2], 6: [4, 4]}.get(
                    kind, [4, 4, 4] if kind < 16 else [4, 4])
        address = at = self.memory.allot(sum(sizes), 16)
        for index, size in enumerate(sizes):
            self.memory.put(at, size, values.get(index, self.random.getrandbits(size * 8)))
            at += size
        return sum(sizes), address

    def in_ModelAnimationsAnimation(self, element):
        places = self.offsets("ModelAnimationsAnimation")
        nodes, frames = self.random.randrange(1, 40), self.random.randrange(1, 6)
        moving = {name: self.random.getrandbits(nodes) for name in ("rotation", "transform", "scale")}
        for name, bits in moving.items():
            self.numbers(element + places[f"node {name} flag data"], (bits & 0xFFFFFFFF, bits >> 32))
        self.memory.put(element + places["node count"], 2, nodes)
        self.memory.put(element + places["frame count"], 2, frames)
        packed = self.random.random() < 0.5
        self.memory.put(element + places["flags"], 2, packed)
        self.pose = [[], []]
        for node in range(nodes):
            for name, sizes in (("rotation", [2] * 4), ("transform", [4] * 3), ("scale", [4])):
                self.pose[moving[name] >> node & 1] += sizes
        self.frames, self.packed, self.rotations = frames, packed, bin(moving["rotation"]).count("1")
        self.plain = len(self.pose[1]) and sum(self.pose[1]) * frames
        self.numbers(element + places["offset to compressed data"], (self.plain if packed else 0,))
        self.memory.put(element + places["frame size"], 2, sum(self.pose[1]))

    def animation_defaults(self, element):
        return sum(self.pose[0]), self.blob(self.pose[0]) if self.pose[0] else 0

    def animation_frames(self, element):
        sizes = self.pose[1] * self.frames
        if self.packed:
            at, offsets, rest = 44 + 4 * self.rotations, [], []
            for number, group in ((2, 1), (2, 3), (2, 3), (4, 1), (2, 1), (4, 3), (4, 3), (4, 1), (2, 1), (4, 1), (4, 1)):
                count = 2 * group * self.random.randrange(1, 4)
                offsets.append(at)
                rest += [number] * count
                at += number * count
            address = self.memory.allot(sum(sizes) + at, 16)
            after = self.memory.fill(address, sizes, self.random)
            self.numbers(after, offsets)
            self.memory.fill(after + 44, [4] * self.rotations + rest, self.random)
            return sum(sizes) + at, address
        return sum(sizes), self.blob(sizes) if sizes else 0

    # ---------- geometry

    def buffer(self, which, address):
        """a D3D buffer for data at address: made when the header is, its
        address then put where place says"""
        entry = [address, None]
        self.buffers[which].append(entry)
        return entry

    def in_ModelGeometryPart(self, element):
        places = self.offsets("ModelGeometryPart")
        kind, count = self.random.randrange(2), self.random.randrange(1, 9)
        strip = self.blob([2] * (count + 2 if kind else count * 3))
        self.memory.put(element + places["triangle buffer type"], 2, kind)
        self.numbers(element + places["triangle count"], (count, strip))
        self.buffer(1, strip)[1] = (self.memory, element + places["triangle offset 2"])
        kind, count = self.random.choice((4, 5)), self.random.randrange(1, 9)
        vertices = self.blob(map_swap.VERTICES[kind] * count)
        self.memory.put(element + places["vertex type"], 2, kind)
        self.numbers(element + places["vertex count"], (count,))
        self.numbers(element + places["vertex pointer"], (vertices,))
        self.buffer(0, vertices)[1] = (self.memory, element + places["vertex offset"])

    def in_ScenarioStructureBSPMaterial(self, element):
        places = self.offsets("ScenarioStructureBSPMaterial")
        self.counts = []
        for which, (name, kind) in enumerate((("rendered", 1), ("lightmap", 3))):
            count = self.random.randrange(1, 9)
            vertices = self.blob(map_swap.VERTICES[kind] * count)
            self.memory.put(element + places[f"{name} vertices type"], 2, kind)
            self.numbers(element + places[f"{name} vertices count"], (count,))
            self.buffer(which, vertices)[1] = (self.memory, element + places[f"{name} vertices index pointer"])
            self.counts.append(count)

    def material_vertices(self, element):
        sizes = map_swap.VERTICES[1] * self.counts[0] + map_swap.VERTICES[3] * self.counts[1]
        return sum(sizes), self.blob(sizes)

    def buffer_tables(self):
        """the header's two arrays of D3D buffers: (count, address) each"""
        tables = []
        for which in (0, 1):
            entries, self.buffers[which] = self.buffers[which], []
            address = self.memory.allot(12 * len(entries), 4)
            for index, (data, (memory, place)) in enumerate(entries):
                self.numbers(address + index * 12, (self.random.getrandbits(32), data, 0))
                memory.put(place, 4, address + index * 12)
            tables += [len(entries), address]
        return tables

    # ---------- the map

    def make(self):
        self.groups = list(self.definitions.groups)
        scenario = self.groups.index(map_swap.SCNR)
        bsp_tag = self.groups.index(map_swap.SBSP)
        header = self.tags.allot(0x24)
        table = self.tags.allot(0x20 * len(self.groups))
        self.names = [self.string(f"tags\\{self.definitions.groups[group]}") for group in self.groups]
        roots = {}
        for index, group in enumerate(self.groups):
            if group != map_swap.SBSP:
                roots[index] = self.block(self.definitions.groups[group], 1)
        references = self.tags.allot(0x20 * 2)
        self.numbers(self.bsp_block, (2, references, 0))
        tables = self.buffer_tables()
        for index, group in enumerate(self.groups):
            self.numbers(table + index * 0x20, (group, 0xFFFFFFFF, 0xFFFFFFFF, self.datum(index), self.names[index],
                                                roots.get(index, 0), 0, 0))
        self.numbers(header, (table, self.datum(scenario), self.random.getrandbits(32), len(self.groups), *tables,
                              0x74616773))
        bsps = []
        for index in range(2):
            self.memory = Memory(BSP_ADDRESS)
            start = self.memory.allot(0x18)
            root = self.block("ScenarioStructureBSP", 1)
            self.numbers(start, (root, *self.buffer_tables(), map_swap.SBSP))
            self.memory.data += b"\0" * (-len(self.memory.data) % 512)
            bsps.append(self.memory)
        self.memory = self.tags
        # the file: header, bsps, tags
        offset = map_swap.HEADER_SIZE
        written = [(place, 4) for place in map_swap.HEADER_LONGS] + [(0x60, 2)]
        body = bytearray()
        for index, bsp in enumerate(bsps):
            self.numbers(references + index * 0x20, (offset + len(body), len(bsp.data), BSP_ADDRESS, 0, map_swap.SBSP,
                                                     self.names[bsp_tag], 0, self.datum(bsp_tag)))
            written += [(offset + len(body) + at, size) for at, size in bsp.written]
            body += bsp.data
        self.tags.data += b"\0" * (-len(self.tags.data) % 512)
        tag_offset = offset + len(body)
        written += [(tag_offset + at, size) for at, size in self.tags.written]
        body += self.tags.data
        head = bytearray(map_swap.HEADER_SIZE)
        struct.pack_into("<4s6I", head, 0, b"daeh", 5, offset + len(body), 0, tag_offset, len(self.tags.data), 0)
        head[0x20:0x24], head[0x40:0x4F] = b"test", b"01.10.12.2276\0\0"
        struct.pack_into("<H", head, 0x60, 1)
        struct.pack_into("<I", head, 0x64, self.random.getrandbits(32))
        head[0x7FC:] = b"toof"
        packed = zlib.compress(bytes(body))
        return bytes(head) + bytes(body), bytes(head) + packed + b"\0" * (-(len(head) + len(packed)) % 4096), written


def unpacked(raw):
    return raw[:map_swap.HEADER_SIZE] + zlib.decompressobj().decompress(raw[map_swap.HEADER_SIZE:])


def check(seed, definitions, folder, with_bench):
    plain, packed, written = Maker(seed, definitions).make()
    source, target = Path(folder) / "little/test.map", Path(folder) / "big/test.map"
    for path in (source, target):
        path.parent.mkdir(exist_ok=True)
    source.write_bytes(packed)
    swapper = map_swap.Swapper(source, definitions)
    problems = [f"the converter says: {what} ({times})" for what, times in swapper.problems.items()]
    for region, count, starts in swapper.unknown():
        problems.append(f"{count} bytes of the {region.name} not reached, first at {starts[0]:#x}")
    if swapper.padding:
        problems.append(f"padding in use: {dict(swapper.padding)}")
    target.write_bytes(swapper.output())
    result = unpacked(target.read_bytes())

    expected = numpy.frombuffer(plain, dtype=numpy.uint8).copy()
    old = numpy.frombuffer(plain, dtype=numpy.uint8)
    final = {}
    for offset, size in written:
        final[offset] = size
    for size in (2, 4):
        places = numpy.array([offset for offset, wide in final.items() if wide == size])
        for byte in range(size):
            expected[places + byte] = old[places + size - 1 - byte]
    got = numpy.frombuffer(result, dtype=numpy.uint8)
    wrong = numpy.flatnonzero(expected != got) if len(expected) == len(got) else [0]
    if len(wrong):
        problems.append(f"{len(wrong)} bytes are not what they should be, first at {int(wrong[0]):#x} of the file")

    again = got.copy()
    for region in swapper.all:
        again[region.offset:region.offset + len(region.data)] = map_swap.turned(
            got[region.offset:region.offset + len(region.data)], region.parts)
    if not numpy.array_equal(again[map_swap.HEADER_SIZE:], old[map_swap.HEADER_SIZE:]):
        problems.append("converted twice, it is not the original")

    said = 0
    if with_bench:
        outputs = []
        for machine, path in (("x86", source), ("ppc", target)):
            done = bench.run(machine, "validate", [str(path.resolve())], capture_output=True, text=True, errors="replace")
            outputs.append((done.returncode, (done.stdout + done.stderr).replace(str(path.resolve()), "MAP")))
        said = len(outputs[0][1].splitlines())
        if outputs[0] != outputs[1]:
            first, second = (text.splitlines() for _, text in outputs)
            differ = [(a, b) for a, b in zip(first + [""] * len(second), second + [""] * len(first)) if a != b]
            problems.append(f"the validator differs ({outputs[0][0]} and {outputs[1][0]}; {len(first)} and {len(second)} "
                            f"lines), first: {differ[0] if differ else ''}")
            (Path(folder) / "x86.txt").write_text(outputs[0][1])
            (Path(folder) / "ppc.txt").write_text(outputs[1][1])
    print(f"seed {seed}: {len(final):,} numbers in {len(plain):,} bytes, {said} lines from the validator: "
          f"{'wrong' if problems else 'right'}")
    for problem in problems:
        print("  " + problem)
    return not problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--keep", help="a folder to leave the last maps in")
    parser.add_argument("--no-bench", action="store_true")
    args = parser.parse_args()
    definitions, right = TagDefinitions(), True
    with tempfile.TemporaryDirectory() as folder:
        for seed in range(args.seed, args.seed + args.runs):
            right &= check(seed, definitions, args.keep or folder, not args.no_bench)
    return not right


if __name__ == "__main__":
    sys.exit(main())
