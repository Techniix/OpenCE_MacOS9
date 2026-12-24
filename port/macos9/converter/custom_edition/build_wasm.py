#!/usr/bin/env python3
"""Makes src/custom_edition.wasm: the converter's Custom Edition part.

    python3 port/macos9/converter/custom_edition/build_wasm.py

Wants clang with WebAssembly, and wasi-libc (Ubuntu: clang lld wasi-libc
libclang-rt-dev-wasm32). The result is kept in the repository, so that the
page and the command line are made without them.
"""

import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
GAME = ROOT / "port/linux/game"
THIRD = ROOT / "port/third_party"
FLAGS = ["--target=wasm32-wasi", "-O2", "-fno-strict-aliasing", "-Wno-multichar", "-Wno-four-char-constants",
         f"-I{HERE / 'shim'}", f"-I{GAME}", f"-I{THIRD / 'monocypher'}"]


def main():
    out = HERE.parent / "src/custom_edition.wasm"
    with tempfile.TemporaryDirectory() as folder:
        objects = []
        for source, flags in ((HERE / "convert_ce.c", ["-Wall", "-Wextra"]), (GAME / "cache_file_formats.c", []),
                              (GAME / "custom_edition_sounds.c", ["-w"]), (THIRD / "monocypher/monocypher.c", []),
                              (THIRD / "stb_vorbis/stb_vorbis.c", ["-w", "-DSTB_VORBIS_NO_STDIO", "-DSTB_VORBIS_NO_PUSHDATA_API"])):
            objects.append(str(Path(folder) / (source.stem + ".o")))
            subprocess.check_call(["clang", *FLAGS, *flags, "-c", str(source), "-o", objects[-1]])
        subprocess.check_call(["clang", "--target=wasm32-wasi", "-mexec-model=reactor", "-Wl,--strip-all",
                               "-Wl,-z,stack-size=262144", "-Wl,--export=free", *objects, "-lm", "-o", str(out)])
    print(f"{out}: {out.stat().st_size} bytes")


if __name__ == "__main__":
    main()
