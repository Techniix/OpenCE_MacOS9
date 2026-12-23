#!/usr/bin/env python3
"""The Mac OS 9 build: for now, compiles the game's units for PowerPC.

    python3 configure.py --release --lto=off --pgo=off   # writes the unit list's config
    python3 port/macos9/build.py                         # build/macos9/obj, build/macos9/report.txt

Runs Retro68's powerpc-apple-macos-gcc, from RETRO68 (its toolchain folder)
or, without it, from the ghcr.io/autc04/retro68 Docker image. Nothing is
linked yet: the report counts the units that compile and lists the first
error of each that does not.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path("build/macos9")
IMAGE = "ghcr.io/autc04/retro68"
IMAGE_TOOLCHAIN = "/Retro68-build/toolchain"

# the Linux build's code generation (tools/linux_build.py) as gcc spells it,
# less what is x86's; no fused multiply-add, which would change the results
# network games compare
FLAGS = [
    "-mcpu=750", "-malign-natural", "-fms-extensions", "-fshort-wchar", "-fcommon",
    "-fno-strict-aliasing", "-fwrapv", "-fno-delete-null-pointer-checks",
    "-ffp-contract=off", "-fno-math-errno", "-fsigned-char", "-O2", "-std=gnu89", "-w",
    "-ffunction-sections", "-fdata-sections",
    "-DHALO_RELEASE", "-D__STRICT_ANSI__",
    "-Wno-error=incompatible-pointer-types", "-Wno-error=int-conversion",
    "-Wno-error=implicit-function-declaration", "-Wno-error=implicit-int",
    "-Wno-error=return-type", "-Wno-error=return-mismatch",
    "-Wno-error=declaration-missing-parameter-type",
] + [f"-fno-builtin-{name}" for name in (
    "wcslen", "wcschr", "wcsrchr", "wcscmp", "wcsncmp", "wcscpy", "wcsncpy", "wcscat", "wcsncat")]


def units(port):
    """The game's units: source/ less port/linux/port.json's exclusions, and
    port/linux/game."""
    game = port["game"]
    excluded = game["exclude"]
    found = sorted(Path(game["root"]).rglob("*.c"))
    found = [p for p in found if not any(
        p.as_posix().startswith(e) if e.endswith("/") else p.as_posix() == e for e in excluded)]
    return found, sorted(Path(port["game_sources"]).glob("*.c"))


# the OpenGL 4.5 renderer's files, which port/retro_gl takes the place of
# (port/win98/build.py)
RETRO_GL_REPLACED = {"d3d8_gl.c", "xbox_textures.c", "nv2a_vsh.c", "nv2a_psh.c", "gl_functions.c", "xgpu_post.c",
                     "xgpu_text.c", "hud_hires.c", "text_hires.c"}
SDL_URL, SDL_TAG = "https://github.com/libsdl-org/SDL", "release-3.4.16"
THIRD_PARTY = "port/third_party"


def sdl_include():
    """SDL 3's headers, cloned the first time (retro_sdl has its functions)."""
    clone = BUILD / "third_party" / "SDL3"
    if not (clone / "include").is_dir():
        clone.parent.mkdir(parents=True, exist_ok=True)
        subprocess.check_call(["git", "clone", "-q", "--depth", "1", "--filter=blob:none", "--sparse",
                               "--branch", SDL_TAG, SDL_URL, str(clone)])
        subprocess.check_call(["git", "-C", str(clone), "sparse-checkout", "set", "include"])
    return clone / "include"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("filter", nargs="?", default="", help="only units whose path contains this")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    args = parser.parse_args()
    os.chdir(ROOT)

    sdl = sdl_include()
    if "RETRO68" not in os.environ and "HALO_IN_DOCKER" not in os.environ:
        return subprocess.call(["docker", "run", "--rm", "--user", f"{os.getuid()}:{os.getgid()}",
                                "-e", "HALO_IN_DOCKER=1", "-e", f"RETRO68={IMAGE_TOOLCHAIN}",
                                "-v", f"{ROOT}:/src", "-w", "/src", "--entrypoint", "python3", IMAGE,
                                "port/macos9/build.py", *sys.argv[1:]])

    port = json.loads(Path("port/linux/port.json").read_text())
    cc = f"{os.environ['RETRO68']}/bin/powerpc-apple-macos-gcc"
    semantics = BUILD / "halo_msvc_semantics.h"
    BUILD.mkdir(parents=True, exist_ok=True)
    subprocess.check_call([sys.executable, "tools/linux_msvc_semantics.py", "--exclude-static",
                           "--all-inlines", "--tags", "source", "--inlines", "source",
                           "--inlines", "port/include/xdk", "--output", str(semantics)])
    includes = ["-Iport/macos9/include", "-Iport/linux/include", "-iquote", "port/linux/game"]
    includes += [f"-D{d}" for d in port["game"]["defines"]]
    includes += [f"-I{d}" for d in port["game"]["include_dirs"]]
    includes += ["-idirafter", "port/include/xdk"]
    common = [cc, *FLAGS, "-include", "port/macos9/include/halo_macos9_prefix.h", "-include", str(semantics), *includes]

    # the platform layer sees the SDK's declarations and the host's own, C11
    platform_semantics = BUILD / "platform_msvc_semantics.h"
    subprocess.check_call([sys.executable, "tools/linux_msvc_semantics.py", "--exclude-static",
                           "--inlines", "port/include/xdk", "--output", str(platform_semantics)])
    platform = [cc, *[f for f in FLAGS if f not in ("-std=gnu89", "-D__STRICT_ANSI__")], "-std=gnu11",
                "-DHALO_LINUX_PLATFORM_LAYER", "-include", "port/macos9/include/halo_macos9_prefix.h",
                "-include", str(platform_semantics), "-Iport/macos9/include/posix", "-Iport/linux/src",
                *[f"-I{THIRD_PARTY}/{name}" for name in ("tomlc17", "expat", "kcp", "monocypher", "zlib")],
                "-iquote", "port/linux/include", "-Isource", "-Isource/cseries", f"-I{sdl}",
                "-Iport/macos9/include",
                "-Iport/include/xdk", "-Iport/retro_gl/include", "-Iport/retro_sdl/include"]
    commands = {"source": common, "port/linux/game": common}

    def compile_unit(source, common):
        output = BUILD / "obj" / source.with_suffix(".o")
        output.parent.mkdir(parents=True, exist_ok=True)
        result = subprocess.run([*common, "-c", str(source), "-o", str(output)], capture_output=True, text=True)
        error = re.search(r"^.*(?:error|Error):.*$", result.stderr, re.M)
        return source, result.returncode, error.group(0) if error else result.stderr.strip()[-300:]

    game, port_units = units(port)
    report, failed = [], 0
    retro = sorted(Path("port/retro_gl/src").glob("*.c")) + [Path("port/retro_sdl/src/common.c")]
    layer = [p for p in sorted(Path("port/linux/src").glob("*.c")) if p.name not in RETRO_GL_REPLACED]
    for name, group in (("source", game), ("port/linux/game", port_units), ("port/retro_gl, port/retro_sdl", retro),
                        ("port/linux/src", layer)):
        group = [u for u in group if args.filter in u.as_posix()]
        with ThreadPoolExecutor(args.jobs) as pool:
            results = list(pool.map(lambda unit: compile_unit(unit, commands.get(name, platform)), group))
        errors = [(s, e) for s, code, e in results if code]
        failed += len(errors)
        report.append(f"{name}: {len(group) - len(errors)} of {len(group)} units compile")
        kinds = Counter(re.sub(r"^.*?(error:)", r"\1", e) for _, e in errors)
        report += [f"  {count:4} {kind}" for kind, count in kinds.most_common(25)]
        report += [f"    {s}: {e}" for s, e in errors]
    text = "\n".join(report) + "\n"
    (BUILD / "report.txt").write_text(text)
    print("\n".join(line for line in report if not line.startswith("    ")  or "error" in line[:12]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
