#!/usr/bin/env python3
"""Builds the whole game for a big-endian PowerPC (and x86) Linux, to run
under qemu-user as a dedicated server: no window, no graphics, no sound.

    python3 port/macos9/tools/bench_game.py          # build/macos9/bench/{ppc,x86}/halo
    qemu-ppc -s 1048576 build/macos9/bench/ppc/halo --server --config config.toml

What the Mac build's game code gets wrong because of byte order shows here,
next to the x86 program built the same way. The units and their flags are the
Linux build's own (tools/linux_build.py), as configure.py writes them. Needs
what bench.py needs, cmake and ninja; it builds SDL from source.
"""

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BENCH = Path("build/macos9/bench")
SDL_URL, SDL_TAG = "https://github.com/libsdl-org/SDL", "release-3.4.16"
SDL_OFF = ("SHARED TESTS TEST_LIBRARY GPU RENDER CAMERA X11 WAYLAND KMSDRM ALSA PULSEAUDIO PIPEWIRE JACK SNDIO HIDAPI ALTIVEC "
           "DBUS IBUS LIBUDEV VULKAN").split()
X86 = ["clang", "--target=i686-linux-gnu", "-m32", "-msse2", "-mfpmath=sse",
       "-idirafter", "/usr/include/x86_64-linux-gnu"]
COMPILERS = {"ppc": ["powerpc-linux-gnu-gcc", "-mcpu=750"], "x86": X86}
MAC_PREFIX = "port/macos9/include/halo_macos9_prefix.h"


def sdl(target, window=False):
    source = BENCH / "SDL3"
    if not source.is_dir():
        subprocess.check_call(["git", "clone", "-q", "--depth", "1", "--branch", SDL_TAG, SDL_URL, str(source)])
    build = BENCH / target / ("sdl-window" if window else "sdl")
    off = [name for name in SDL_OFF if name != "X11"] if window else SDL_OFF
    libraries = BENCH / target / "libraries"
    if window:
        # (the names a linker looks for, which only the 64-bit packages have)
        libraries.mkdir(parents=True, exist_ok=True)
        for library in sorted(Path("/usr/lib/i386-linux-gnu").glob("lib*.so.*")):
            link = libraries / (library.name.split(".so.")[0] + ".so")
            if not link.exists():
                link.symlink_to(library)
    if not (build / "libSDL3.a").exists():
        compiler = COMPILERS[target]
        subprocess.check_call(
            ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", "-DCMAKE_SYSTEM_NAME=Linux",
             f"-DCMAKE_SYSTEM_PROCESSOR={'ppc' if target == 'ppc' else 'i686'}", f"-DCMAKE_C_COMPILER={compiler[0]}",
             f"-DCMAKE_C_FLAGS={' '.join(compiler[1:])}", "-DCMAKE_BUILD_TYPE=Release", "-DSDL_STATIC=ON",
             "-DSDL_UNIX_CONSOLE_BUILD=ON", *[f"-DSDL_{name}=OFF" for name in off],
             *([f"-DCMAKE_LIBRARY_PATH={libraries.resolve()}", "-DSDL_X11_XTEST=OFF"] if window else [])], stdout=subprocess.DEVNULL)
        subprocess.check_call(["ninja", "-C", str(build)], stdout=subprocess.DEVNULL)
    return source / "include", build / "libSDL3.a"


def linux_units(release):
    """(source, arguments) of the Linux build's units"""
    options = ["--release"] if release else []
    subprocess.check_call([sys.executable, "configure.py", "--lto=off", "--pgo=off", "--portable", *options],
                          stdout=subprocess.DEVNULL)
    generated = ["build/linux/halo_msvc_semantics.h", "build/linux/platform_msvc_semantics.h",
                 "build/linux/generated/hud_hires_assets.c", "build/linux/generated/server_ui_assets.c"]
    subprocess.check_call(["ninja", *generated], stdout=subprocess.DEVNULL)
    found = {}
    for entry in json.loads(subprocess.check_output(["ninja", "-t", "compdb"])):
        if entry.get("output", "").startswith("build/linux/obj/") and entry["file"] != "tools/map_validate.c":
            arguments = shlex.split(entry["command"])[1:]
            found[entry["file"]] = arguments[:arguments.index("-c")]
    return found


def translate(target, arguments):
    """the Linux build's arguments, for this compiler"""
    out, skip = [], 0
    for index, argument in enumerate(arguments):
        if skip:
            skip -= 1
        elif argument in ("-MF", "-isystem"):
            skip = 1
        elif argument == "-MMD" or re.match(r"--(target|sysroot)|-m(32|arch)|-fstack-protector", argument):
            pass
        elif target == "ppc" and argument in ("-malign-double", "-Wno-error=incompatible-function-pointer-types",
                                              "-freg-struct-return"):  # (Mac OS 9's ABI returns them in memory)
            pass
        elif target == "ppc" and argument == "port/linux/include/halo_linux_prefix.h":
            # (MSVC's _itoa, not the glibc function of that name)
            prefix = MAC_PREFIX
            if "-DHALO_LINUX_PLATFORM_LAYER" in arguments:
                prefix = "port/macos9/include/halo_macos9_platform_prefix.h"
            out += [prefix, "-Iport/macos9/include/posix", "-Iport/macos9/include", "-D_itoa=halo_itoa", "-D_itow=halo_itow"]
        else:
            out.append(argument.replace("build/linux/", f"{BENCH}/{target}/")
                       if target == "ppc" and "semantics" in argument else argument)
    return out


def semantics(target):
    """bench.py's, for gcc: its static functions left out"""
    for name, options in (("halo", ["--all-inlines", "--tags", "source", "--inlines", "source"]), ("platform", [])):
        subprocess.check_call([sys.executable, "tools/linux_msvc_semantics.py", "--exclude-static", *options, "--inlines",
                               "port/include/xdk", "--output", str(BENCH / target / f"{name}_msvc_semantics.h")])


def build(target, release, jobs, retro=False, net=False, window=False):
    folder = BENCH / target
    folder.mkdir(parents=True, exist_ok=True)
    include, library = sdl(target, window)
    semantics(target)
    units = linux_units(release)
    units["port/macos9/tools/state_trace.c"] = units["port/linux/game/network_test.c"]
    units["port/macos9/tools/sampler.c"] = ["-O2"]
    units["port/macos9/tools/slow_clock.c"] = ["-O2", "-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64", "-D_TIME_BITS=64"]
    if target == "ppc":
        units["port/macos9/src/msvc_gcc.c"] = ["-O2"]
        units["port/macos9/src/start.c"] = ["-O2"]
        units["source/shell/shell_xbox.c"] = ["-Dmain=halo_main", *units["source/shell/shell_xbox.c"]]
        # the Mac's memory: a window anywhere, and pages it can not protect
        units["port/macos9/src/window.c"] = ["-O2"]
        # and its threads, which give way to each other
        units["port/macos9/src/threads.c"] = ["-O2", "-D_GNU_SOURCE", "-Iport/macos9/include/posix"]
        units["port/macos9/src/memory_watch.c"] = units.pop("port/linux/src/memory_watch.c")
        units["port/macos9/src/net_order.c"] = units["port/linux/game/network_test.c"]
        # and the sockets of a machine alone: a local game's (or this
        # machine's own, to play with another build)
        if not net:
            units["port/macos9/src/net_ot.c"] = ["-O2"]
            units["port/web/src/web_net.c"] = ["-O2", "-std=gnu11", "-D_GNU_SOURCE", "-Iport/macos9/include/posix",
                                               "-Iport/linux/src", "-DWEB_NET_MACHINE"]
            del units["port/linux/src/posix_net.c"]
        # (graphics drivers' files: it finds glibc's open with dlsym, which a
        # static program has not)
        del units["port/linux/src/posix_trace_marker.c"]
    objects = folder / ("release" if release else "debug")
    if retro:
        # (port/retro_gl for the OpenGL 4.5 renderer, as port/macos9/build.py)
        import importlib.util
        spec = importlib.util.spec_from_file_location("mac_build", "port/macos9/build.py")
        mac = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mac)
        # (with the benchmark: HALO_BENCHMARK=1 runs it)
        units = {source: [*arguments, "-DHALO_BENCHMARK"] for source, arguments in units.items()}
        layer = [*units["port/linux/src/xinput_sdl.c"], "-Iport/retro_gl/include"]
        for name in mac.RETRO_GL_REPLACED:
            del units[f"port/linux/src/{name}"]
        for source in [*Path("port/retro_gl/src").glob("*.c"), Path("port/macos9/tools/gl_recorder.c")]:
            units[str(source)] = layer

    def compile_unit(item):
        source, arguments = item
        output, depends = (objects / source).with_suffix(".o"), (objects / source).with_suffix(".d")
        stamp = output.with_suffix(".args")
        command = [*COMPILERS[target], *translate(target, arguments), "-w", "-isystem", str(include),
                   *(["-fsigned-char", "-ffunction-sections", "-fdata-sections"]), "-MD", "-MF", str(depends),
                   "-c", source, "-o", str(output)]
        # (its inputs and its command unchanged: the object is kept)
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

    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(compile_unit, units.items()))
    failed = [(source, errors) for source, code, errors, _ in results if code]
    for source, errors in failed:
        print(f"{source}:", "\n".join(line for line in errors.splitlines() if "error" in line)[:600])
    if failed:
        return 1
    program = folder / ("halo-window" if window else "halo-net" if net and target == "ppc" else "halo-retro" if retro else "halo" if not release else "halo-release")
    compiler = COMPILERS[target][:3] if target == "x86" else COMPILERS[target]
    listing = objects / f"{program.name}.txt"
    listing.write_text("\n".join(json.dumps(output) for *_, output in results))
    code = subprocess.run([*compiler, *(["-static"] if target == "ppc" else []), "-no-pie", "-g", "-Wl,--gc-sections", "-Wl,--wrap=objects_update",
                           "-Wl,--wrap=__clock_gettime64", "-Wl,--wrap=__gettimeofday64",
                           "-Wl,--wrap=clock_gettime", "-Wl,--wrap=gettimeofday",
                           # (SDL's waits too: port/macos9/src/threads.c)
                           *([f"-Wl,--wrap=SDL_{name}" for name in ("GL_GetProcAddress", "CreateWindow", "GL_CreateContext",
                                                                     "GL_MakeCurrent", "GL_SetSwapInterval", "GL_SwapWindow")]
                             if retro else []),
                           *(["-Wl,--wrap=SDL_Delay", "-Wl,--wrap=SDL_DelayPrecise"] if target == "ppc" else []),
                           "-o", str(program), f"@{listing}",
                           str(library), "-lm", "-lpthread", "-ldl", *(["-latomic"] if target == "ppc" else [])], capture_output=True, text=True)
    lines = [line for line in code.stderr.splitlines() if "statically linked" not in line and "In function" not in line]
    print("\n".join(lines[:80]))
    if code.returncode == 0:
        print(program)
    return code.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("targets", nargs="*", default=["ppc", "x86"], help="ppc, x86 (both)")
    parser.add_argument("--release", action="store_true", help="without the game's assertions")
    parser.add_argument("--retro", action="store_true",
                        help="with the OpenGL 1.1 renderer, written down (gl_recorder.c, gl_replay.c): halo-retro")
    parser.add_argument("--net", action="store_true",
                        help="with this machine's sockets, for games between builds (ppc's is halo-net)")
    parser.add_argument("--window", action="store_true",
                        help="x86 with the PC's own renderer and an X11 window, for what a scene should look like "
                             "(Xvfb and Mesa's i386 packages: libgl1-mesa-dri:i386 libgl1:i386 libx11-6:i386 "
                             "libxext6:i386 libxcursor1:i386 libxi6:i386 libxrandr2:i386 libxss1:i386): halo-window")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    args = parser.parse_args()
    os.chdir(ROOT)
    return max(build(target, args.release, args.jobs, args.retro, args.net, args.window) for target in args.targets)


if __name__ == "__main__":
    sys.exit(main())
