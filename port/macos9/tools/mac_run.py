#!/usr/bin/env python3
"""Runs the Mac OS 9 application (build.py's Halo.pef) in mac_run.c's small
Toolbox, under qemu-ppc, and names the functions a fault is in:

    python3 port/macos9/tools/mac_run.py <folder> [seconds]

The folder is the program's own, as on the Mac: a "maps" folder of converted
maps in it. "Halo Log.txt" and the settings are written there. gl_recorder.c's
and mac_run.c's variables (HALO_GL_RECORD, MAC_RUN_KEYS...) are the
environment's.
"""

import bisect
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/macos9"
RETRO68 = ["docker", "run", "--rm", "-v", f"{ROOT}:/src", "-w", "/src", "--entrypoint",
           "/Retro68-build/toolchain/bin/powerpc-apple-macos-nm", "ghcr.io/autc04/retro68"]


def symbols():
    listing = subprocess.run([*RETRO68, "-n", "build/macos9/Halo.xcoff"], capture_output=True, text=True).stdout
    found = [(int(line[0], 16), line[2]) for line in map(str.split, listing.splitlines())
             if len(line) == 3 and line[1] in "tT" and line[2].startswith(".")]
    return found


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    program = BUILD / "mac_run"
    here = Path(__file__).parent
    if not program.exists() or program.stat().st_mtime < max((here / name).stat().st_mtime
                                                             for name in ("mac_run.c", "gl_recorder.c")):
        subprocess.check_call(["powerpc-linux-gnu-gcc", "-mcpu=750", "-static", "-O1", "-g", "-w", "-std=gnu11",
                               "-fno-stack-protector", "-DGL_RECORDER_ALONE", f"-I{ROOT}/port/retro_gl/include",
                               "-o", str(program), str(here / "mac_run.c")])
    code = subprocess.run(["timeout", "-k", "5", sys.argv[2] if len(sys.argv) > 2 else "120", "qemu-ppc", "-s", "1048576",
                           "-B", "0x100000000", str(program), str(BUILD / "Halo.pef"), sys.argv[1]],
                          stderr=subprocess.PIPE, text=True, errors="replace")
    names = None
    for line in code.stderr.splitlines():
        place = re.search(r"mac_run: (?:signal .* code (\w+), from (\w+)|frame (\w+))", line)
        print(line)
        if place:
            names = names or symbols()
            starts = [address for address, _ in names]
            for offset in filter(None, place.groups()):
                index = bisect.bisect_right(starts, int(offset, 16) + names[0][0]) - 1
                if 0 <= index and int(offset, 16) < 0x2000000:
                    print(f"    {names[index][1]} + {int(offset, 16) + names[0][0] - starts[index]:#x}")
    return code.returncode


if __name__ == "__main__":
    sys.exit(main())
