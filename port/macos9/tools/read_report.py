#!/usr/bin/env python3
"""Reads the benchmark's reports, "Halo Report.txt" from testers' Macs:

    python3 port/macos9/tools/read_report.py report.txt [more.txt ...] [-p folder] [--sections 12]

For each: the machine, the card and what of it does not draw as it should, and
the scenes: how long a frame took and what for, and how fast the game would
play there. The benchmark runs one tick (a thirtieth of a second) a frame, so
that all machines draw the same; a machine that draws fewer than 30 frames a
second runs several ticks for each, and those take their time too:

    seconds a frame = the picture's / (1 - 30 * a tick's)

With -p the scenes' pictures are written there, as PNG files. With more than
one report a table compares them. What wrote them: port/retro_gl/src/
retro_benchmark.c. Reports are from people: nothing in them is run, only read.
"""

import argparse
import base64
import re
import struct
import sys
import zlib
from pathlib import Path

LINE_LIMIT = 4000
PICTURE_LIMIT = 4096 * 4096 * 3
TICKS = 30
# (what a tick is made of, and is not drawing)
TICK_SECTIONS = ("game_time_update",)


class Report:
    def __init__(self, path):
        self.path, self.values, self.checks, self.extensions = Path(path), {}, [], []
        self.scenes, self.notes, self.log, self.steps, self.ended = [], [], [], [], False
        lines = [line[:LINE_LIMIT] for line in re.split(r"\r\n|\r|\n", self.path.read_text("mac_roman"))]
        if not lines[0].startswith("OpenCE Halo benchmark report"):
            raise ValueError(f"{path}: not a benchmark report")
        self.scene, index = None, 0
        while index < len(lines):
            index = self.line(lines, index) + 1

    def line(self, lines, index):
        line = lines[index]
        name, _, rest = line.partition(" ")
        if line.startswith("| "):
            self.log.append(line[2:])
        elif line.startswith("== step "):
            self.steps.append(line[8:])
            self.scene = None
        elif line == "== end":
            self.ended = True
        elif line.startswith("== ") and "the game's own log" not in line:
            self.notes.append(line[3:])
        elif name == "measured":
            level, detail, ticks = rest.split(" ", 2)
            self.scene = {"map": level, "detail": detail, "ticks": ticks, "times": [], "sections": {}, "picture": None}
            self.scenes.append(self.scene)
        elif name == "check":
            self.checks.append(rest)
        elif name == "extension":
            self.extensions.append(rest)
        elif name == "frame_times" and self.scene:
            self.scene["times"] += [int(value) for value in rest.split()]
        elif name == "section" and self.scene:
            section, milliseconds, count = rest.split()
            self.scene["sections"][section] = float(milliseconds)
        elif name == "picture" and self.scene:
            width, height, size = (int(value) for value in rest.split())
            letters = []
            while index + 1 < len(lines) and re.fullmatch(r"[A-Za-z0-9+/]{4,76}", lines[index + 1]):
                index += 1
                letters.append(lines[index])
            self.scene["picture"] = picture(width, height, base64.b64decode("".join(letters))[:size])
        elif name and self.scene and re.fullmatch(r"[a-z_]+", name):
            self.scene[name] = rest
        elif name:
            self.values.setdefault(name, rest)
        return index

    def name(self):
        mac = self.values.get("mac_model") or f"machine {self.values.get('mac_machine', '?')}"
        return f"{mac}, {self.values.get('processor_mhz', '?')} MHz, {self.values.get('gl_renderer', 'no OpenGL')}"


def picture(width, height, packed):
    """the rows as they were, of what retro_benchmark_picture wrote; None when it is cut short"""
    if width * height * 3 > PICTURE_LIMIT:
        return None
    try:
        rows = bytearray(zlib.decompressobj().decompress(packed, width * height * 3))
    except zlib.error:
        return None
    if len(rows) != width * height * 3:
        return None
    for at in range(width * 3, len(rows)):
        rows[at] = (rows[at] + rows[at - width * 3]) & 0xff
    return width, height, bytes(rows)


def png(path, image):
    width, height, rows = image

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    body = b"".join(b"\0" + rows[y * width * 3:(y + 1) * width * 3] for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(body, 9)) + chunk(b"IEND", b""))


def number(scene, name):
    return float(scene.get(name, "0").split()[0])


def speed(scene):
    """frames a second in play, a frame's milliseconds without a tick, and a tick's"""
    frame = number(scene, "frame_ms")
    tick = sum(scene["sections"].get(section, 0.0) for section in TICK_SECTIONS)
    drawn = max(frame - tick, 0.001)
    share = 1 - TICKS * tick / 1000
    # (at 30 frames a second and more there is a tick a frame at the most;
    # a machine too slow for its ticks alone runs 7 a frame, and slows down)
    if share <= 0 or drawn / share > 7000 / TICKS:
        return 1000 / (drawn + 7 * tick), drawn, tick
    return 1000 * share / drawn, drawn, tick


def show(report, sections, folder):
    values = report.values
    print(f"{report.path}: {report.name()}")
    print(f"  version {values.get('version', '?')}, {'whole' if report.ended else 'NOT FINISHED: the last step was ' + (report.steps or ['none'])[-1]}")
    for note in report.notes:
        print(f"  note: {note}")
    for title, names in (
            ("Mac", ("mac_model", "mac_compatible", "mac_os", "processor", "processor_mhz", "bus_mhz", "memory_mb", "virtual_memory",
                     "memory_free_kb", "screen", "maps")),
            ("processor", ("integer_mops", "transform_mvertices", "divide_mops", "copy_16k_mb_per_s", "copy_200k_mb_per_s",
                           "copy_700k_mb_per_s", "copy_4m_mb_per_s", "read_4m_mlines_per_s", "clock_read_us", "disk_read_mb_per_s",
                           "disk_seek_ms")),
            ("card", ("gl_renderer", "gl_version", "gl_bits", "gl_units", "gl_texture_memory_kb", "detail_of_this_machine")),
            ("card's speed", [name for name in values if re.match("fill_|triangles_|upload_|clear_", name)])):
        print(f"  {title}: " + ", ".join(f"{name} {values[name]}" for name in names if name in values))
    bad = [check for check in report.checks if check.startswith("BAD")]
    if report.checks:
        print(f"  drawn as it should be: {len(report.checks) - len(bad)} of {len(report.checks)}")
    for check in bad:
        print(f"    {check}")
    for index, scene in enumerate(report.scenes):
        fps, drawn, tick = speed(scene)
        print(f"  {scene['map']} at {scene['detail']}: {fps:.1f} frames a second in play "
              f"(a picture {drawn:.1f} ms, a tick {tick:.1f}; the slowest frame {number(scene, 'frame_slowest_ms'):.0f})")
        print("    vertex programs {} ms, pixel shaders and textures {}, OpenGL {}, swap {}, sound {}; {} draws, {} vertices, "
              "{} textures sent".format(*(scene.get(name, "?") for name in (
                  "vertex_programs_ms", "pixel_shaders_ms", "opengl_ms", "swap_ms", "sound_mix_ms", "draws", "vertices", "textures_sent"))))
        largest = sorted(scene["sections"].items(), key=lambda item: -item[1])[:sections]
        print("    " + ", ".join(f"{name} {milliseconds:.1f}" for name, milliseconds in largest))
        if folder and scene["picture"]:
            path = folder / f"{re.sub(r'[^A-Za-z0-9_-]+', '-', report.path.stem)}-{index}-{re.sub('[^a-z0-9]', '', scene['map'])}-" \
                f"{re.sub('[^a-z]', '', scene['detail'])}.png"
            png(path, scene["picture"])
            print(f"    {path}")
    print()


def compare(reports):
    print("frames a second in play")
    for index, report in enumerate(reports):
        print(f"  {index + 1}: {report.path.name}, {report.name()}")
    print(f"  {'':22}" + "".join(f"{index + 1:>8}" for index in range(len(reports))))
    keys = []
    for report in reports:
        keys += [key for key in ((scene["map"], scene["detail"]) for scene in report.scenes) if key not in keys]
    for key in keys:
        row = ""
        for report in reports:
            found = [scene for scene in report.scenes if (scene["map"], scene["detail"]) == key]
            row += f"{speed(found[0])[0]:8.1f}" if found else f"{'':>8}"
        print(f"  {' '.join(key):22}{row}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("reports", nargs="+")
    parser.add_argument("-p", "--pictures", type=Path, help="the folder to write the scenes' pictures to")
    parser.add_argument("--sections", type=int, default=10, help="how many of a scene's parts to show")
    arguments = parser.parse_args()
    if arguments.pictures:
        arguments.pictures.mkdir(parents=True, exist_ok=True)
    reports = [Report(path) for path in arguments.reports]
    for report in reports:
        show(report, arguments.sections, arguments.pictures)
    if len(reports) > 1:
        compare(reports)
    return 0


if __name__ == "__main__":
    sys.exit(main())
