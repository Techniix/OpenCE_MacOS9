#!/usr/bin/env python3
"""Checks that the linker gave every shared zeroed variable its room.

    python3 port/macos9/tools/check_room.py

The toolchain's linker for XCOFF can place such a variable (a tentative or
weak definition) with less than its size, so that it runs into the next one or
past the end of the program's data. This compares the sizes in the objects with
the places in the linked program.
"""

import bisect
import struct
import sys
from pathlib import Path

BUILD = Path(__file__).resolve().parents[3] / "build/macos9"
EXTERNAL, HIDDEN, WEAK = 2, 107, 111
COMMON = 3  # a control section's type
TABLE_ENTRIES = (3, 15, 16)  # classes of the table of contents


def symbols(data):
    """Each control section's name, address, section, type, class and size."""
    if data[:2] != b"\x01\xdf":
        return
    table, count = struct.unpack_from(">II", data, 8)
    strings = table + 18 * count
    index = 0
    while index < count:
        entry = data[table + 18 * index:table + 18 * index + 18]
        value, section, _, storage, extra = struct.unpack(">IhHBB", entry[8:])
        if entry[:4] == b"\0\0\0\0":
            start = strings + struct.unpack(">I", entry[4:8])[0]
            name = data[start:data.index(b"\0", start)]
        else:
            name = entry[:8].rstrip(b"\0")
        if storage in (EXTERNAL, HIDDEN, WEAK) and extra:
            last = table + 18 * (index + extra)
            yield (name.decode("latin1"), value, section, data[last + 10] & 7, data[last + 11],
                   struct.unpack_from(">I", data, last)[0], storage)
        index += 1 + extra


def main():
    sizes = {}
    for path in [*(BUILD / "obj").rglob("*.o"), *(BUILD / "third_party").rglob("*.o")]:
        for name, _, _, kind, _, size, storage in symbols(path.read_bytes()):
            if kind == COMMON and storage != HIDDEN:
                sizes[name] = max(sizes.get(name, 0), size)
    places, taken = {}, set()
    for name, value, section, _, kind, _, _ in symbols((BUILD / "Halo.xcoff").read_bytes()):
        if section in (2, 3) and kind not in TABLE_ENTRIES:
            taken.add(value)
            places.setdefault(name, value)
    taken = sorted(taken)
    short = []
    for name, size in sorted(sizes.items()):
        if name in places:
            after = bisect.bisect_right(taken, places[name])
            room = taken[after] - places[name] if after < len(taken) else 1 << 32
            if room < size:
                short.append((name, size, room))
    for name, size, room in short:
        print(f"{name}: {size} bytes, room for {room}")
    print(f"{sum(name in places for name in sizes)} variables, {len(short)} with too little room")
    return 1 if short else 0


if __name__ == "__main__":
    sys.exit(main())
