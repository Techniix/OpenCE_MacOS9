#!/usr/bin/env python3
"""Runs parts of the game on a big-endian PowerPC, without a Mac.

    python3 port/macos9/tools/bench.py build          # build/macos9/bench/{ppc,x86}/...
    python3 port/macos9/tools/bench.py validate --strict big/bloodgulch.map
    python3 port/macos9/tools/bench.py --x86 validate --strict bloodgulch.map

The game's units are compiled for PowerPC Linux (big-endian, 32-bit pointers
and longs, as on Mac OS 9) with the Mac build's prefix, and run under
qemu-user. The same programs built for x86 tell a byte order fault from any
other. Programs: validate (tools/map_validate.c, the tag validator) and
schema (schema_dump.c).

Needs gcc-powerpc-linux-gnu and qemu-user; and for x86, clang and libc6-dev-i386.
"""

import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "port/macos9"))
import build as mac  # noqa: E402

BENCH = Path("build/macos9/bench")
ZLIB = Path("port/third_party/zlib")
TARGETS = {
    "ppc": (["powerpc-linux-gnu-gcc", "-mcpu=750", "-fno-eliminate-unused-debug-types"], ["-static"],
            # (its stack out of the way of the Custom Edition maps' address)
            ["qemu-ppc", "-s", "1048576"]),
    "x86": (["clang", "--target=i686-linux-gnu", "-m32", "-msse2", "-malign-double",
             "-idirafter", "/usr/include/x86_64-linux-gnu"], ["-static"], []),
}
# (the shared list of what a validator is made of: tools/linux_build.py)
VALIDATOR = [Path("port/linux/game") / name for name in ("tag_validate.c", "tag_relocate.c", "cache_file_formats.c")]


def compile_program(target, name, sources):
    cc, ldflags, _ = TARGETS[target]
    folder = BENCH / target
    port = json.loads(Path("port/linux/port.json").read_text())["game"]
    semantics = BENCH / "halo_msvc_semantics.h"
    subprocess.check_call([sys.executable, "tools/linux_msvc_semantics.py", "--exclude-static", "--all-inlines",
                           "--tags", "source", "--inlines", "source", "--inlines", "port/include/xdk",
                           "--output", str(semantics)])
    # (Retro68's gcc is newer than Linux distributions': it has errors to turn
    # off that they do not)
    flags = [f for f in mac.FLAGS if not re.search("^-mcpu|^-malign|return-mismatch|missing-parameter", f)]
    if target == "x86":
        prefix = "port/linux/include/halo_linux_prefix.h"
    else:
        prefix = "port/macos9/include/halo_macos9_prefix.h"
    game = [*cc, *flags, "-g", "-include", prefix, "-include", str(semantics), "-Iport/linux/include",
            "-iquote", "port/linux/game", *[f"-D{d}" for d in port["defines"]],
            *[f"-I{d}" for d in port["include_dirs"]], "-idirafter", "port/include/xdk"]
    host = [*cc, "-std=gnu11", "-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64", "-O2", "-g", "-w",
            "-Iport/linux/src", f"-I{ZLIB}", "-DZ_PREFIX", "-Dz_errmsg=z_port_errmsg"]

    def one(source):
        output = folder / "obj" / source.with_suffix(".o")
        output.parent.mkdir(parents=True, exist_ok=True)
        command = host if source.parts[0] == "tools" or ZLIB in source.parents else game
        subprocess.run([*command, "-c", str(source), "-o", str(output)], check=True)
        return str(output)

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        objects = list(pool.map(one, sources))
    program = folder / name
    # (the headers' inline functions, which gcc leaves in every unit, call
    # more of the game than these programs have: unused ones go)
    subprocess.run([*cc, *ldflags, "-Wl,--gc-sections", "-o", str(program), *objects, "-lm",
                    # (what map_validate.c gives the schemas' checks, which
                    # only printing them never calls)
                    *(["-Wl,--unresolved-symbols=ignore-all"] if name == "schema" else [])], check=True)
    return program


def program(target, name):
    """the program, compiled if any of its sources is newer"""
    schemas = sorted(Path("port/linux/game").glob("tag_schema*.c"))
    sources = [*VALIDATOR, *schemas, *[ZLIB / f"{n}.c" for n in
                                       ("adler32", "crc32", "inffast", "inflate", "inftrees", "uncompr", "zutil")]]
    sources.append(Path({"validate": "tools/map_validate.c", "schema": "port/macos9/tools/schema_dump.c"}[name]))
    built = BENCH / target / name
    newest = max(p.stat().st_mtime for p in [*sources, Path("port/linux/game/tag_schema.h"),
                                             Path("port/macos9/include/halo_macos9_prefix.h")])
    if not built.exists() or built.stat().st_mtime < newest:
        compile_program(target, name, sources)
    return built


def run(target, name, arguments, **options):
    os.chdir(ROOT)
    return subprocess.run([*TARGETS[target][2], str(program(target, name)), *arguments], **options)


def main():
    arguments = sys.argv[1:]
    target = "ppc"
    if arguments and arguments[0] == "--x86":
        target, arguments = "x86", arguments[1:]
    if not arguments or arguments[0] not in ("build", "validate", "schema"):
        print(__doc__)
        return 2
    if arguments[0] == "build":
        os.chdir(ROOT)
        for each in TARGETS:
            for name in ("validate", "schema"):
                print(program(each, name))
        return 0
    # (paths are from where the caller is)
    paths = [str(Path(a).resolve()) if Path(a).exists() else a for a in arguments[1:]]
    return run(target, arguments[0], paths).returncode


if __name__ == "__main__":
    sys.exit(main())
