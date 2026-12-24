#!/usr/bin/env python3
"""Finds functions and variables that units declare differently.

    python3 port/macos9/tools/check_prototypes.py

The game's units declare many of the functions they call themselves. Where
one says long * and the definition takes a word *, a little-endian machine
reads the right number all the same; a big-endian one does not. Real and
integer parameters mixed up go wrong on a PowerPC too, whose reals travel in
registers of their own. It has gcc list each unit's declarations (-aux-info)
and compares the sizes and kinds.
"""

import os
import re
import subprocess
import sys
import tempfile
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_game as bench  # noqa: E402

KINDS = [(r"\b(float|double|real|FLOAT)\b", "real"), (r"\blong long\b|__int64|LARGE_INTEGER", "8"),
         (r"\b(char|boolean|byte|BYTE|CHAR|Uint8|uint8_t)\b", "1"), (r"\b(short|word|wchar_t|WORD|WCHAR|uint16_t)\b", "2"),
         (r"\b(int|long|unsigned|tag|pixel32|DWORD|UINT|BOOL|HRESULT|ULONG|LONG|size_t|u?int32_t)\b|\benum\b", "4"), (r"\bvoid\b", "void"), (r"\b(struct|union)\b", "aggregate")]


def kind(text):
    """a type's size and kind, as far as the calling code cares"""
    text = re.sub(r"\b(const|volatile|register)\b", " ", text)
    if "(*)" in text or "..." in text:
        return "function" if "(*)" in text else "..."
    pointers = text.count("*") + text.count("[")
    base = next((name for pattern, name in KINDS if re.search(pattern, text)), "?")
    if pointers > 1:
        return "pointer to pointer"
    if pointers and base in ("void", "aggregate", "?"):
        return "pointer"
    return ("pointer to " if pointers else "") + base


def differs(a, b):
    if a == b or "?" in (a, b):
        return False
    pointers = [x.startswith("pointer") or x == "function" for x in (a, b)]
    if all(pointers):
        return "pointer" not in (a, b) and "function" not in (a, b)
    # (an int register holds a pointer, a long or a short, extended, alike)
    small = {"1", "2", "4", "pointer"}
    return not {re.sub("^pointer.*|^function", "pointer", x) for x in (a, b)} <= small


def split(parameters):
    out, depth, start = [], 0, 0
    for index, character in enumerate(parameters):
        depth += (character == "(") - (character == ")")
        if character == "," and not depth:
            out.append(parameters[start:index])
            start = index + 1
    return out + [parameters[start:]]


def main():
    os.chdir(bench.ROOT)
    bench.semantics("ppc")
    units = [(s, a) for s, a in bench.linux_units(False).items()
             if s.startswith(("source/", "port/linux/")) and "zlib" not in s and "/posix_" not in s]
    found = defaultdict(lambda: defaultdict(set))

    def declarations(unit):
        source, arguments = unit
        with tempfile.NamedTemporaryFile("r", suffix=".X") as out:
            subprocess.run([*bench.COMPILERS["ppc"], *bench.translate("ppc", arguments), "-w", "-isystem",
                            str(bench.BENCH / "SDL3/include"), "-O0", "-aux-info", out.name, "-S", "-o", os.devnull,
                            source], check=True, stderr=subprocess.DEVNULL)
            return out.read()

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for text in pool.map(declarations, units):
            for match in re.finditer(r"^/\* (\S.*?):(\d+):(\w+) \*/ (extern|static) (.*?)\b(\w+) \((.*)\);", text, re.M):
                place, line, how, linkage, result, name, parameters = match.groups()
                if linkage == "static" or place.startswith("/usr"):
                    continue
                signature = (kind(result), *map(kind, split(re.sub(r";?\s*/\*.*", "", parameters))))
                found[name][signature].add((f"{place}:{line}", how[-1] in "F" or how.endswith("F")))
    count = 0
    for name, signatures in sorted(found.items()):
        items = sorted(signatures.items(), key=lambda item: -len(item[1]))
        base = next((s for s, places in items if any(defined for _, defined in places)), items[0][0])
        for signature, places in items:
            if signature == base or len(signature) == 2 and signature[1] == "void" and len(base) == 2:
                continue
            if len(signature) != len(base) or any(differs(a, b) for a, b in zip(signature, base)):
                count += 1
                print(f"{name}: {signature} at {sorted(p for p, _ in places)[0]}, defined {base} "
                      f"at {sorted(p for p, _ in signatures[base])[0]}")
    print(f"{len(found)} functions, {count} declared differently")
    return 1 if count else 0


if __name__ == "__main__":
    sys.exit(main())
