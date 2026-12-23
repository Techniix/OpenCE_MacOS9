"""The maps' structures, field by field, from Invader's tag definitions.

Invader (https://github.com/SnowyMouse/invader, GPL-3.0) describes every tag
group of Halo's in JSON. They are read from a clone (build/macos9/third_party,
made the first time, or INVADER_DEFINITIONS), not copied here. The method is
Halo 64's (https://github.com/JackTulli/halo-64, tools/n64/tagdefs.py, CC0).
"""

import json
import os
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CLONE = ROOT / "build/macos9/third_party/invader"
URL = "https://github.com/SnowyMouse/invader"
# the commit the layouts were checked against the game's own structures with
# (check_layouts.py)
COMMIT = "20a2301"

# a primitive's size, and the size of the numbers in it
PRIMITIVES = {
    "int8": (1, 1), "uint8": (1, 1), "int16": (2, 2), "uint16": (2, 2), "Index": (2, 2),
    "int32": (4, 4), "uint32": (4, 4), "float": (4, 4), "Angle": (4, 4), "Fraction": (4, 4),
    "TagID": (4, 4), "TagFourCC": (4, 4), "Pointer": (4, 4), "ColorARGBInt": (4, 4),
    "Point2D": (8, 4), "Point3D": (12, 4), "Vector2D": (8, 4), "Vector3D": (12, 4),
    "Euler2D": (8, 4), "Euler3D": (12, 4), "ColorRGB": (12, 4), "ColorARGB": (16, 4),
    "Quaternion": (16, 4), "Plane2D": (12, 4), "Plane3D": (16, 4), "Matrix": (36, 4),
    "Rectangle2D": (8, 2), "Point2DInt": (4, 2), "TagString": (32, 1),
    # (by its node's type: map_swap.py's scripts)
    "ScenarioScriptNodeValue": (4, 4),
}
BLOCK, DATA, REFERENCE = "TagReflexive", "TagDataOffset", "TagDependency"
COMPOUND = {REFERENCE: 16, BLOCK: 12, DATA: 20}


def definitions():
    if "INVADER_DEFINITIONS" in os.environ:
        return Path(os.environ["INVADER_DEFINITIONS"])
    folder = CLONE / "src/tag/hek/definition"
    if not folder.is_dir():
        CLONE.parent.mkdir(parents=True, exist_ok=True)
        subprocess.check_call(["git", "clone", "-q", "--filter=blob:none", "--no-checkout", URL, str(CLONE)])
        subprocess.check_call(["git", "-C", str(CLONE), "sparse-checkout", "set", "--no-cone",
                               "/src/tag/hek/definition/", "/include/invader/hek/fourcc.hpp", "/LICENSE.md"])
        subprocess.check_call(["git", "-C", str(CLONE), "checkout", "-q", COMMIT])
    return folder


# blocks of the Xbox's that Invader's layouts do not have there: a meter's
# overlays, where the PC version put a number of its own
METER_BLOCKS = {
    ("UnitHUDInterface", 0x14C): "HUDInterfaceMultitextureOverlay",
    ("UnitHUDInterface", 0x23C): "HUDInterfaceMultitextureOverlay",
    ("UnitHUDInterfaceAuxiliaryPanel", 0xD4): "HUDInterfaceMultitextureOverlay",
    ("WeaponHUDInterfaceMeter", 0x7C): "HUDInterfaceMultitextureOverlay",
}
# a group whose tags are laid out as another's (a list of tags)
SAME_AS = {"ui_widget_collection": "tag_collection"}


class Field:
    """offset, name, type, count (elements), size (an element's), number (the
    size of the numbers in it; 0 padding), structure (an inline structure's,
    or a block's elements')"""
    __slots__ = ("offset", "name", "type", "count", "size", "number", "structure", "inline", "raw")


class TagDefinitions:
    def __init__(self, folder=None, fixes=True):
        folder = Path(folder) if folder else definitions()
        self.structures, self.widths, self.groups = {}, {}, {}
        classes = {}
        for path in sorted(folder.glob("*.json")):
            for item in json.loads(path.read_text(encoding="utf-8")):
                if item["type"] == "struct":
                    self.structures[item["name"]] = item
                    if "class" in item:
                        classes[item["class"]] = item["name"]
                elif item["type"] == "enum":
                    self.widths[item["name"]] = 2
                elif item["type"] == "bitfield":
                    self.widths[item["name"]] = item["width"] // 8
        header = folder.parents[3] / "include/invader/hek/fourcc.hpp"
        for name, value in re.findall(r"TAG_FOURCC_([A-Z_]+) = (0x[0-9A-Fa-f]+)", header.read_text(encoding="utf-8")):
            name = SAME_AS.get(name.lower(), name.lower())
            if name in classes:
                self.groups[int(value, 16)] = classes[name]
        # {structure: {offset: a number's size}}: check_layouts.py --write
        path = Path(__file__).resolve().parent / "layout_fixes.json"
        self.fixes = {name: {int(offset): size for offset, size in places.items()}
                      for name, places in json.loads(path.read_text()).items()} if fixes and path.exists() else {}
        self._fields = {}

    def size(self, structure):
        return self.structures[structure]["size"]

    def fields(self, structure):
        """a structure's fields, those of the one it inherits first"""
        if structure in self._fields:
            return self._fields[structure]
        item = self.structures[structure]
        fields, offset = [], 0
        if "inherits" in item:
            fields, offset = list(self.fields(item["inherits"])), self.size(item["inherits"])
        for raw in item.get("fields", []):
            field = Field()
            kind = raw["type"]
            field.raw, field.offset, field.name, field.type = raw, offset, raw.get("name", ""), kind
            field.count = raw.get("count", 1) * (2 if raw.get("bounds") else 1)
            field.structure, field.inline = raw.get("struct"), False
            if kind == "pad":
                field.size, field.count, field.number = raw["size"], 1, 0
            elif kind in PRIMITIVES:
                field.size, field.number = PRIMITIVES[kind]
            elif kind in COMPOUND:
                field.size, field.number = COMPOUND[kind], 4
            elif kind in self.widths:
                field.size = field.number = self.widths[kind]
            else:
                field.size, field.number = self.size(kind), 0
                field.structure, field.inline = kind, True
            fields.append(field)
            offset += field.size * field.count
        if offset != item["size"]:
            raise ValueError(f"{structure}: its fields take {offset} bytes, not {item['size']}")
        self._fields[structure] = fields
        return fields

    def flat(self, structure):
        """every field of a structure, inline structures opened and arrays
        split, as the game has them: (offset, name, field)"""
        fixes = self.fixes.get(structure, {})
        fields = []
        for offset, name, field in self.opened(structure):
            overlays = METER_BLOCKS.get((structure, offset))
            if overlays:
                field = self.made("multitexture overlays", offset, BLOCK, COMPOUND[BLOCK], 4, overlays)
                name = field.name
            fields.append((offset, name, field))
        # (a block takes the place of all that was there)
        for at in [offset for (name, offset) in METER_BLOCKS if name == structure]:
            fields = [entry for entry in fields if entry[0] <= at or entry[0] >= at + COMPOUND[BLOCK]] + \
                [(offset + at + COMPOUND[BLOCK] - offset, name, self.made("", at + COMPOUND[BLOCK], "pad",
                 offset + field.size - at - COMPOUND[BLOCK], 0, None)) for offset, name, field in fields
                 if at < offset < at + COMPOUND[BLOCK] < offset + field.size]
        if fixes:
            fields = self.fixed(fields, fixes)
        fields.sort(key=lambda entry: entry[0])
        at = 0
        for offset, name, field in fields:
            if offset != at:
                raise ValueError(f"{structure}: {name} at {offset:#x}, not {at:#x}")
            at += field.size
        return fields

    @staticmethod
    def made(name, offset, kind, size, number, structure):
        field = Field()
        field.raw, field.offset, field.name, field.type, field.count = {}, offset, name, kind, 1
        field.size, field.number, field.structure, field.inline = size, number, structure, False
        return field

    def fixed(self, fields, fixes):
        """the game's numbers in place of the padding and the numbers that
        they are in; what is left of those is bytes or padding still"""
        taken = {at for offset, size in fixes.items() for at in range(offset, offset + size)}
        out = [(offset, "", self.made("", offset, "fixed", size, size, None)) for offset, size in fixes.items()]
        for offset, name, field in fields:
            free = [at for at in range(offset, offset + field.size) if at not in taken]
            if len(free) == field.size:
                out.append((offset, name, field))
                continue
            step = field.number or 1
            for at in range(offset, offset + field.size, step):
                left = [byte for byte in range(at, at + step) if byte not in taken]
                if field.type == "pad":
                    out += [(byte, name, self.made(name, byte, "pad", 1, 0, None)) for byte in left]
                elif len(left) == step:
                    # (a number that no fix touches stays)
                    out.append((at, name, self.made(name, at, "fixed", step, step, None)))
                else:
                    out += [(byte, name, self.made(name, byte, "fixed", 1, 1, None)) for byte in left]
        return out

    def opened(self, structure, base=0, prefix=""):
        for field in self.fields(structure):
            for index in range(field.count):
                offset = base + field.offset + index * field.size
                name = prefix + field.name
                if field.inline:
                    yield from self.opened(field.structure, offset, name + ".")
                else:
                    yield offset, name, field
