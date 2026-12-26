#!/usr/bin/env python3
"""The Mac OS 9 build: build/macos9/Halo, a PowerPC application.

    python3 port/macos9/build.py              # build/macos9/Halo.{bin,dsk}, build/macos9/report.txt
    python3 port/macos9/build.py actor        # only compiles the units whose path contains this

The game's units and the platform layer's are the Linux build's own
(tools/linux_build.py, as configure.py writes them), less what a Mac has no
use for or its own of (LEFT_OUT, MAC_SOURCES), compiled with Retro68's
powerpc-apple-macos-gcc from RETRO68 (its toolchain folder) or, without it,
from the ghcr.io/autc04/retro68 Docker image. The report has the first error
of each unit that does not compile and what the link lacks.
"""

import argparse
import json
import os
import re
import struct
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "port/macos9/tools"))
BUILD = Path("build/macos9")
IMAGE = "ghcr.io/autc04/retro68"
IMAGE_TOOLCHAIN = "/Retro68-build/toolchain"
JOBS = BUILD / "jobs.json"
SDL_URL, SDL_TAG = "https://github.com/libsdl-org/SDL", "release-3.4.16"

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
MAC_FLAGS = ["-mcpu=750", "-malign-natural", "-fsigned-char", "-ffunction-sections", "-fdata-sections", "-w",
             # (the system's variables are at addresses in the first page)
             "--param=min-pagesize=0",
             "-Wno-error=incompatible-pointer-types", "-Wno-error=int-conversion",
             "-Wno-error=implicit-function-declaration"]

# the OpenGL 4.5 renderer's files, which port/retro_gl takes the place of
# (port/win98/build.py)
RETRO_GL_REPLACED = {"d3d8_gl.c", "xbox_textures.c", "nv2a_vsh.c", "nv2a_psh.c", "gl_functions.c", "xgpu_post.c",
                     "xgpu_text.c", "hud_hires.c", "text_hires.c"}
LEFT_OUT = re.compile(
    r"port/linux/src/(posix_\w+|memory_watch|updater|server_http)\.c|port/third_party/(mbedtls|miniupnpc)/")
MAC_SOURCES = ["port/macos9/src/*.c", "port/retro_sdl/src/common.c", "port/retro_sdl/src/macos9.c",
               "port/retro_sdl/src/macos9_pads.c",
               "port/web/src/web_net.c"]
# (import libraries of the system's: InterfaceLib is Retro68's own default)
LIBRARIES = ["-lThreadsLib", "-lAppearanceLib"]


def sdl_include():
    """SDL 3's headers, cloned the first time (retro_sdl has its functions)."""
    clone = BUILD / "third_party" / "SDL3"
    if not (clone / "include").is_dir():
        clone.parent.mkdir(parents=True, exist_ok=True)
        subprocess.check_call(["git", "clone", "-q", "--depth", "1", "--filter=blob:none", "--sparse",
                               "--branch", SDL_TAG, SDL_URL, str(clone)])
        subprocess.check_call(["git", "-C", str(clone), "sparse-checkout", "set", "include"])
    return clone / "include"


def translate(arguments):
    """the Linux build's arguments for Retro68's gcc"""
    out, skip = [], 0
    layer = "-DHALO_LINUX_PLATFORM_LAYER" in arguments
    for argument in arguments:
        if skip:
            skip -= 1
        elif argument in ("-MF", "-isystem"):
            skip = 1
        elif argument == "-MMD" or re.match(r"--(target|sysroot)|-m(32|arch)|-fstack-protector|-W|-g$|-fno-pic", argument):
            pass
        elif argument in ("-malign-double", "-freg-struct-return", "-fno-omit-frame-pointer"):
            pass
        elif argument == "port/linux/include/halo_linux_prefix.h":
            out.append(f"port/macos9/include/halo_macos9_{'platform_' if layer else ''}prefix.h")
        elif "semantics" in argument:
            out.append(argument.replace("build/linux/", f"{BUILD}/"))
        else:
            out.append(argument)
    if layer:
        out = ["-Iport/macos9/include/posix", *out]
    return ["-Iport/macos9/include", *MAC_FLAGS, *out, "-DHALO_RELEASE", "-DHALO_BENCHMARK"]


def jobs():
    """what to compile, (source, arguments) each"""
    import bench_game as bench
    sdl = sdl_include()
    for name, options in (("halo", ["--all-inlines", "--tags", "source", "--inlines", "source"]), ("platform", [])):
        subprocess.check_call([sys.executable, "tools/linux_msvc_semantics.py", "--exclude-static", *options, "--inlines",
                               "port/include/xdk", "--output", str(BUILD / f"{name}_msvc_semantics.h")])
    linux = bench.linux_units(True)
    platform = translate(linux["port/linux/src/xinput_sdl.c"])
    units = {}
    for source, arguments in linux.items():
        if LEFT_OUT.match(source) or Path(source).name in RETRO_GL_REPLACED and source.startswith("port/linux/src"):
            continue
        units[source] = translate(arguments)
    for source in Path("port/retro_gl/src").glob("*.c"):
        units[str(source)] = [*platform, "-Iport/retro_gl/include"]
    units["source/shell/shell_xbox.c"].append("-Dmain=halo_main")
    # (as data: the linker gives some weak zeroed globals no room of their own,
    # and global_window_parameters lay over global_tag_instances)
    units["port/linux/src/halo_linker_common.c"].append("-fno-zero-initialized-in-bss")
    host = [*MAC_FLAGS, "-O2", "-std=gnu11", "-Iport/macos9/include/posix", "-Iport/retro_sdl/include", "-Iport/linux/src"]
    for pattern in MAC_SOURCES:
        for source in Path(".").glob(pattern):
            units[str(source)] = platform if source.name in ("memory_watch.c", "absent.c") else \
                units["port/linux/game/network_chat.c"] if source.name == "net_order.c" else \
                [*host, "-DWEB_NET_MACHINE"] if source.name == "web_net.c" else host
    return [(source, [*arguments, f"-I{sdl}"]) for source, arguments in sorted(units.items())]


def data_section_pad(path, extra=4096):
    """Asks for more memory after the program's data than the linker counted:
    it can give the last variables too little, and what they hold then falls
    into the block after it."""
    data = bytearray(path.read_bytes())
    for index in range(struct.unpack_from(">H", data, 32)[0]):
        header = 40 + 28 * index
        if data[header + 24] in (1, 2):  # data, plain or packed
            total = struct.unpack_from(">I", data, header + 8)[0]
            struct.pack_into(">I", data, header + 8, total + extra)
    path.write_bytes(data)


def has_bundle(path):
    """The file's flag (MacBinary's header) that has the Finder look in it for its icon."""
    data = bytearray(path.read_bytes())
    data[73] |= 0x20
    crc = 0
    for byte in data[:124]:
        crc ^= byte << 8
        for _ in range(8):
            crc = (crc << 1 ^ (0x1021 if crc & 0x8000 else 0)) & 0xFFFF
    struct.pack_into(">H", data, 124, crc)
    path.write_bytes(data)


def compile_and_link(filter_text, threads):
    """(where the toolchain is)"""
    toolchain = Path(os.environ["RETRO68"])
    cc = str(toolchain / "bin/powerpc-apple-macos-gcc")

    def compile_unit(job):
        source, arguments = job
        output = BUILD / "obj" / source.replace(" ", "_")
        output = output.with_suffix(".o")
        depends, stamp = output.with_suffix(".d"), output.with_suffix(".args")
        command = [cc, *arguments, "-MD", "-MF", str(depends), "-c", source, "-o", str(output)]
        if output.exists() and stamp.exists() and stamp.read_text() == " ".join(command):
            made = output.stat().st_mtime
            needs = re.sub(r"\\\n", " ", depends.read_text()).split(": ", 1)[1]
            needs = [part.replace("\\ ", " ") for part in re.split(r"(?<!\\)\s+", needs.strip())]
            if all(Path(part).exists() and Path(part).stat().st_mtime <= made
                   for part in needs if "semantics.h" not in part):
                return source, 0, "", str(output)
        output.parent.mkdir(parents=True, exist_ok=True)
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode == 0:
            stamp.write_text(" ".join(command))
        return source, result.returncode, result.stderr, str(output)

    units = [job for job in json.loads(JOBS.read_text()) if filter_text in job[0]]
    with ThreadPoolExecutor(threads) as pool:
        results = list(pool.map(compile_unit, units))
    report = [f"{sum(not code for _, code, _, _ in results)} of {len(results)} units compile"]
    for source, code, errors, _ in results:
        if code:
            lines = [line for line in errors.splitlines() if "error" in line]
            report += [f"  {source}: {lines[0] if lines else errors[-300:]}"]
    failed = any(code for _, code, _, _ in results)
    if not failed and not filter_text:
        listing = BUILD / "objects.txt"
        listing.write_text("\n".join(output for *_, output in results))
        program = BUILD / "Halo.xcoff"
        link = subprocess.run([cc, "-o", str(program), f"@{listing}", *LIBRARIES, "-lm", "-Wl,-bbigtoc", "-Wl,-gc-sections"],
                              capture_output=True, text=True)
        missing = Counter(re.findall(r"undefined reference to [`‘]\.?([^'’]+)", link.stderr))
        report += [f"link: {'done' if not link.returncode else 'failed'}, {len(missing)} missing"]
        report += [f"  {name} ({count})" for name, count in sorted(missing.items())]
        report += [line for line in link.stderr.splitlines() if "undefined reference" not in line and
                   "in function" not in line][:40]
        failed = link.returncode != 0
        if not failed:
            tools = toolchain / "bin"
            subprocess.check_call([str(tools / "MakePEF"), str(program), "-o", str(BUILD / "Halo.pef")])
            data_section_pad(BUILD / "Halo.pef")
            subprocess.check_call([str(tools / "Rez"), "port/macos9/halo.r", "-I", "port/macos9", "-I", str(toolchain / "RIncludes"), "-I",
                                   str(toolchain / "powerpc-apple-macos/RIncludes"),
                                   "--data", str(BUILD / "Halo.pef"), "-o", str(BUILD / "Halo.bin"),
                                   "--cc", str(BUILD / "Halo.dsk"), "-t", "APPL", "-c", "HalO"])
            has_bundle(BUILD / "Halo.bin")
    (BUILD / "report.txt").write_text("\n".join(report) + "\n")
    print("\n".join(report[:120]))
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("filter", nargs="?", default="", help="only units whose path contains this")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--compile", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    os.chdir(ROOT)
    BUILD.mkdir(parents=True, exist_ok=True)
    if not args.compile:
        JOBS.write_text(json.dumps(jobs()))
        if "RETRO68" not in os.environ:
            return subprocess.call(["docker", "run", "--rm", "--user", f"{os.getuid()}:{os.getgid()}",
                                    "-e", f"RETRO68={IMAGE_TOOLCHAIN}", "-v", f"{ROOT}:{ROOT}", "-w", str(ROOT),
                                    "--entrypoint", "python3", IMAGE, "port/macos9/build.py", "--compile",
                                    "-j", str(args.jobs), args.filter])
    return compile_and_link(args.filter, args.jobs)


if __name__ == "__main__":
    sys.exit(main())
