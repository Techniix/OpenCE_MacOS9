#!/usr/bin/env python3
"""Compares the converter's layouts (tagdefs.py) with the game's structures.

    python3 port/macos9/tools/check_layouts.py

The tag validator's schemas (port/linux/game/tag_schema_*.c) say where each
tag group's blocks, data, references, indices, enums, strings and runtime
values are, with offsets and sizes that the compiler took from the game's
structures. This walks both together, from each group's root through every
block, and reports each place where they do not agree on a structure's size,
on what is at an offset, or on how wide its numbers are.

The schemas leave plain numbers out, so each structure is then compared whole
with the game's: every member the compiler's debugging information gives it
(pyelftools).

    python3 port/macos9/tools/check_layouts.py --write

writes layout_fixes.json: where the game reads a number that Invader's
layouts have as padding, or as wide as another build's. The game's own widths
are the ones that matter: a short read where a long was turned round is the
wrong half of it. Without --write, what is compared has the fixes applied, and
nothing should differ.
"""

import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench  # noqa: E402
from elftools.elf.elffile import ELFFile  # noqa: E402
from tagdefs import BLOCK, DATA, REFERENCE, TagDefinitions  # noqa: E402

SCHEMA_TYPES = ("block", "data", "file data", "reference", "tag index", "block index", "enum", "string", "reset",
                "structure")


def read_schemas(target):
    text = bench.run(target, "schema", [], capture_output=True, text=True, check=True).stdout
    definitions, groups, current = {}, {}, None
    for line in text.splitlines():
        words = line.split()
        if words[0] == "definition":
            current = definitions[words[1]] = (words[2], int(words[3]), [])
        elif words[0] == "field":
            kind, offset, size, count = map(int, words[1:5])
            current[2].append((SCHEMA_TYPES[kind], offset, size, count, words[5], words[6]))
        elif words[2] != "0":
            groups[int(words[1], 16)] = words[2]
    return definitions, groups


# where the game's structure is not what the map has: a tag reference that no
# code reads, in place of the numbers of the messages' icon (as the weapons'
# interface has them there too)
NOT_THE_GAMES = {("GrenadeHUDInterface", offset) for offset in range(0x1B8, 0x1C8)}


class Structures:
    """the game's structures' members, from the bench's program"""

    def __init__(self, target):
        self.types, self.of = {"long": [(0, 4, "long")], "byte": [(0, 1, "byte")], "short": [(0, 2, "short")]}, {}
        for path in sorted(Path("port/linux/game").glob("tag_schema_*.c")):
            # (TAG_SCHEMA_DEFINITION(name, type, fields))
            for name, kind in re.findall(r"TAG_SCHEMA_DEFINITION\(\s*(\w+),\s*([\w ]+?),", path.read_text()):
                self.of[name] = kind.split()[-1]
        wanted = set(self.of.values())
        # (whose schemas macros make)
        wanted |= {"scenario_object_palette_entry", "control_definition"}
        with (bench.BENCH / target / "schema").open("rb") as stream:
            for unit in ELFFile(stream).get_dwarf_info().iter_CUs():
                for die in unit.get_top_DIE().iter_children():
                    if die.tag in ("DW_TAG_structure_type", "DW_TAG_typedef") and "DW_AT_name" in die.attributes:
                        name = die.attributes["DW_AT_name"].value.decode()
                        if name in wanted and (die.tag == "DW_TAG_typedef" or "DW_AT_byte_size" in die.attributes):
                            self.types.setdefault(name, list(self.members(die, 0, "")))

    def get(self, name):
        """a schema definition's structure's name and members"""
        kind = self.of.get(name) or ("scenario_object_palette_entry" if name.endswith("_palette") else name)
        return kind, self.types.get(kind)

    @staticmethod
    def follow(die):
        while die is not None and die.tag in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
            die = die.get_DIE_from_attribute("DW_AT_type") if "DW_AT_type" in die.attributes else None
        return die

    def size(self, die):
        die = self.follow(die)
        if die is None:
            return 0
        if die.tag == "DW_TAG_array_type":
            count = 1
            for child in die.iter_children():
                if child.tag == "DW_TAG_subrange_type":
                    top = child.attributes.get("DW_AT_upper_bound")
                    count *= top.value + 1 if top and isinstance(top.value, int) else 0
            return count * self.size(die.get_DIE_from_attribute("DW_AT_type"))
        size = die.attributes.get("DW_AT_byte_size")
        return size.value if size else 0

    def members(self, die, offset, name):
        """(offset, size, name) of each number in a type; a union's are all of
        its members'"""
        die = self.follow(die)
        if die is None:
            return
        if die.tag in ("DW_TAG_structure_type", "DW_TAG_union_type"):
            for child in die.iter_children():
                if child.tag != "DW_TAG_member":
                    continue
                label = child.attributes["DW_AT_name"].value.decode() if "DW_AT_name" in child.attributes else ""
                if "DW_AT_bit_size" in child.attributes:
                    continue
                place = child.attributes.get("DW_AT_data_member_location")
                yield from self.members(child.get_DIE_from_attribute("DW_AT_type"), offset + (place.value if place else 0),
                                        f"{name}.{label}" if name else label)
        elif die.tag == "DW_TAG_array_type":
            inner = die.get_DIE_from_attribute("DW_AT_type")
            size, total = self.size(inner), self.size(die)
            for index in range(total // size if size else 0):
                yield from self.members(inner, offset + index * size, f"{name}[{index}]")
        else:
            yield offset, self.size(die), name


class Check:
    UNUSED = re.compile("unused|pad", re.I)

    def __init__(self, target="ppc", fixes=True):
        self.fixes = {}
        self.schemas, self.groups = read_schemas(target)
        self.layouts = TagDefinitions(fixes=fixes)
        self.game = Structures(target)
        self.compared, self.faults, self.seen, self.members = 0, [], set(), 0

    def structure(self, schema, layout, where):
        if (schema, layout) in self.seen:
            return
        self.seen.add((schema, layout))
        name, size, _ = self.schemas[schema]
        # (a root's end that the game's structure leaves out does no harm; a
        # block's elements must be as long as the game's)
        if size > self.layouts.size(layout) or size != self.layouts.size(layout) and where.endswith("[]"):
            self.faults.append(f"{where}: {name} is {size} bytes, {layout} {self.layouts.size(layout)}")
        numbers = {}
        for offset, field_name, field in self.layouts.flat(layout):
            if field.type == "pad":
                continue
            for at in range(offset, offset + field.size, field.number):
                numbers[at] = (field.number, field, field_name, at == offset)
        self.fields(schema, 0, numbers, layout, where)
        kind, members = self.game.get(name)
        if members is None:
            self.faults.append(f"{where}: no structure found for {name}")
            return
        for offset, wide, member in members:
            self.members += 1
            others = [m for m in members if m[2] != member and m[0] < offset + wide and offset < m[0] + m[1]]
            # (one of a union's: agreeing with any of them will do, and what
            # is named as unused gives way to the rest)
            if others and (self.UNUSED.search(member) or numbers.get(offset, (0,))[0] in
                           [m[1] for m in others if m[0] == offset]):
                continue
            # (bytes the game's structure only skips)
            if wide == 1 and member.endswith("]"):
                continue
            number = numbers.get(offset, (0, None, "padding"))
            # (a byte inside a wider number)
            inside = next((at for at in range(offset - 3, offset) if at in numbers and at + numbers[at][0] > offset), None)
            if wide == number[0] or wide == 1 and number[0] == 0 and inside is None or \
                    (layout, offset) in NOT_THE_GAMES:
                continue
            if wide not in (1, 2, 4):
                self.faults.append(f"{where}: {kind}.{member} is {wide} bytes")
                continue
            if offset % wide:
                self.faults.append(f"{where}: {kind}.{member} is at {offset:#x}")
                continue
            self.fixes.setdefault(layout, {})[offset] = wide
            self.faults.append(f"{where}: {kind}.{member} (+{offset:#x} of {layout}) is {wide} bytes, "
                               f"but {number[2]} of {number[0]} there")

    def fields(self, schema, base, numbers, layout, where):
        for kind, offset, size, count, inner, name in self.schemas[schema][2]:
            for index in range(count):
                at = base + offset + index * size
                place = f"{where}.{name} (+{at:#x} of {layout})"
                if kind == "structure":
                    self.fields(inner, at, numbers, layout, where)
                    continue
                self.compared += 1
                number, field, field_name, first = numbers.get(at, (0, None, "padding", False))
                wanted = {"block": BLOCK, "data": DATA, "file data": DATA, "reference": REFERENCE}.get(kind)
                if wanted:
                    if not first or field.type != wanted:
                        self.faults.append(f"{place}: a {kind}, but {field_name} there")
                    elif kind == "block" and inner != "0":
                        self.structure(inner, field.structure, f"{where}.{name}[]")
                elif kind == "string":
                    if number != 1:
                        self.faults.append(f"{place}: a string, but {field_name} there")
                elif kind == "reset":
                    # (a value the game sets as it runs, before it reads it:
                    # what the map has there does not matter, but its width
                    # must not cut into a neighbour)
                    if size in (1, 2, 4) and number > size:
                        self.faults.append(f"{place}: {size} bytes, but {field_name} of {number} there")
                elif number != size:
                    self.faults.append(f"{place}: a {kind} of {size} bytes, but {field_name} of {number} there")


def main():
    write = "--write" in sys.argv[1:]
    check = Check(fixes=not write)
    missing = []
    for group, schema in sorted(check.groups.items()):
        name = group.to_bytes(4, "big").decode("latin-1")
        layout = check.layouts.groups.get(group)
        if layout is None:
            missing.append(name)
        else:
            check.structure(schema, layout, name)
    if write:
        text = ",\n".join(f' "{name}": {{' + ", ".join(f'"{offset}": {wide}' for offset, wide in sorted(fixes.items())) +
                          "}" for name, fixes in sorted(check.fixes.items()))
        path = Path(__file__).resolve().parent / "layout_fixes.json"
        path.write_text("{\n" + text + "\n}\n")
        json.loads(path.read_text())
        print(f"{path.name}: {sum(map(len, check.fixes.values()))} numbers in {len(check.fixes)} structures")
        return 0
    print(f"{len(check.groups)} groups, {len(check.seen)} structures, {check.compared} schema fields and "
          f"{check.members} members compared: "
          f"{len(check.faults)} differ")
    for fault in check.faults:
        print("  " + fault)
    if missing:
        print("groups without a layout: " + " ".join(missing))
    return bool(check.faults or missing)


if __name__ == "__main__":
    sys.exit(main())
