#!/usr/bin/env python3
"""Writes src/layouts.json: where the numbers are in the maps' structures.

    python3 port/macos9/converter/make_layouts.py

The same layouts port/macos9/tools/map_swap.py goes by (tagdefs.py: Invader's
tag definitions, GPL-3.0, with the game's own widths), only those a map's tags
can reach, in the few words the converter needs:

    groups      a tag's group (as a number) -> its structure
    structures  name -> [size, numbers, links, fields]
        numbers  [how many, how wide]... in order (0 wide: padding)
        links    [offset, name, kind (1 a block, 2 data, 3 a reference), structure]
        fields   the offsets the converter asks for by name
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
from tagdefs import BLOCK, DATA, REFERENCE, TagDefinitions  # noqa: E402

ASKED = {
    "Scenario": None, "ScenarioBSP": [],
    "ModelAnimationsAnimation": ["frame count", "node count", "flags", "offset to compressed data",
                                 "node rotation flag data", "node transform flag data", "node scale flag data"],
    "ModelGeometryPart": ["triangle buffer type", "vertex type"],
    "ScenarioStructureBSPMaterial": ["rendered vertices type", "lightmap vertices type"],
}


def structure(definitions, name):
    numbers, links = [], []
    for offset, field_name, field in definitions.flat(name):
        width = 0 if field.type == "pad" else field.number
        count = field.size if not width else field.size // width
        if numbers and numbers[-1][1] == width and width:
            numbers[-1][0] += count
        else:
            numbers.append([count, width])
        if field.type in (BLOCK, DATA, REFERENCE):
            links.append([offset, field_name, {BLOCK: 1, DATA: 2, REFERENCE: 3}[field.type]] +
                         ([field.structure] if field.type == BLOCK else []))
    fields = {}
    if name == "Scenario":
        block, = (field for field in definitions.fields(name) if field.structure == "ScenarioBSP")
        fields["bsps"] = block.offset
    elif ASKED.get(name):
        fields = {field.name: field.offset for field in definitions.fields(name) if field.name in ASKED[name]}
    return [definitions.size(name), numbers, links, fields]


def main():
    definitions = TagDefinitions()
    wanted, done = list(definitions.groups.values()) + ["ScenarioStructureBSP"], {}
    while wanted:
        name = wanted.pop()
        if name in done:
            continue
        done[name] = structure(definitions, name)
        wanted += [link[3] for link in done[name][2] if link[2] == 1]
    out = {"groups": {str(group): name for group, name in sorted(definitions.groups.items())},
           "structures": dict(sorted(done.items()))}
    path = HERE / "src/layouts.json"
    path.write_text(json.dumps(out, separators=(",", ":")) + "\n")
    print(f"{len(done)} structures, {path.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
