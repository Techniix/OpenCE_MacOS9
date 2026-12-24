#!/usr/bin/env python3
"""Checks the converter without game data (it needs Node.js, and hfsutils for the discs).

    python3 port/macos9/converter/test_converter.py

- maps made for it (tools/test_map_swap.py's: every structure, every number
  random) come out of the converter as they do out of tools/map_swap.py;
- an Xbox disc's image made of them, with the game's part at each place it can
  be, lists and gives the same maps as the files;
- hfsutils reads the discs it makes, and gives each file back with its type,
  creator and resources; many small maps are shared out over several CDs;
- a small Custom Edition map (tools/test_cache_file_formats.py's, which wants
  pytest) comes out one of the Xbox's kind, its picture and vertices as they
  should be, or is left out with a reason;
- layouts.json is as make_layouts.py makes it now.
"""

import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import map_swap  # noqa: E402
from tagdefs import TagDefinitions  # noqa: E402
from test_map_swap import Maker, unpacked  # noqa: E402

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"


def table(entries):
    """a folder of a disc: a tree by name, no entry across two sectors"""
    out = bytearray()

    def put(low, high):
        if low >= high:
            return 0
        middle = (low + high) // 2
        name, sector, size, attributes = entries[middle]
        length = (14 + len(name) + 3) // 4 * 4
        if len(out) % SECTOR + length > SECTOR:
            out.extend(b"\xff" * (-len(out) % SECTOR))
        at = len(out)
        out.extend((struct.pack("<HHIIBB", 0, 0, sector, size, attributes, len(name)) + name.encode()).ljust(length, b"\xff"))
        struct.pack_into("<2H", out, at, put(low, middle) // 4, put(middle + 1, high) // 4)
        return at
    put(0, len(entries))
    return bytes(out).ljust((len(out) + SECTOR - 1) // SECTOR * SECTOR, b"\xff")


def xbox_disc(path, files, start=0):
    """an image with the files in its maps folder"""
    sector, entries = 40, []
    for name, contents in sorted(files.items(), key=lambda item: item[0].upper()):
        entries.append((name, sector, len(contents), 0x80))
        sector += (len(contents) + SECTOR - 1) // SECTOR
    maps = table(entries)
    root = table([("default.xbe", 39, 4, 0x80), ("maps", 34, len(maps), 0x10), ("media", 0, 0, 0x10)])
    with path.open("wb") as out:
        volume = bytearray(MAGIC.ljust(SECTOR, b"\0"))
        struct.pack_into("<2I", volume, 20, 33, len(root))
        volume[0x7EC:] = MAGIC
        for at, contents in ((32, bytes(volume)), (33, root), (34, maps), (39, b"XBEH")):
            out.seek(start + at * SECTOR)
            out.write(contents)
        for name, at, _, _ in entries:
            out.seek(start + at * SECTOR)
            out.write(files[name])
        out.truncate(start + sector * SECTOR)


def cli(*arguments):
    return subprocess.run(["node", str(HERE / "cli.mjs"), *map(str, arguments)], capture_output=True, text=True, check=True).stdout


def mac_binary(data, resources):
    header = bytearray(128)
    header[1:6] = b"\x04Halo"
    header[65:73] = b"APPLHalO"
    header[73] = 0x20
    struct.pack_into(">2I", header, 83, len(data), len(resources))
    return bytes(header) + data.ljust((len(data) + 127) // 128 * 128, b"\0") + resources.ljust((len(resources) + 127) // 128 * 128, b"\0")


def hfs(*arguments, **options):
    return subprocess.run(arguments, capture_output=True, check=True, **options).stdout


def custom_edition(folder, check):
    sys.path.insert(0, str(HERE.parents[2] / "tools"))
    try:
        import test_cache_file_formats as formats
    except ImportError:
        print("not checked: Custom Edition's maps (there is no pytest)")
        return
    made = formats.Map(model={}, bsp_material={}, shaders=[("scex", {})], in_map_bitmap=(2, 4, 0, 11, 1))
    path = made.write(folder)
    patched = bytearray(path.read_bytes())
    # (the bitmap's depth, which the loader's own tests leave 0)
    struct.pack_into("<H", patched, made.where["in_map_bitmap"] + 8, 1)
    # (and its models' vertices and strips, which are no numbers there)
    start, = struct.unpack_from("<I", patched, made.where["tag_data"] + 0x14)
    patched[start:start + 0x400] = bytes(0x400)
    path.write_bytes(patched)
    cli("--custom", folder, "-o", folder / "out", "--maps")
    out = (folder / "out/test.map").read_bytes()
    version, length = struct.unpack_from(">2I", out, 4)
    tags, size = struct.unpack_from(">2I", out, 0x10)
    base = 0x40440000

    def long(address):
        return struct.unpack_from(">I", out, tags + address - base)[0]
    check("a Custom Edition map made the Xbox's", out[:4] == b"head" and version == 5 and length == len(out) and
          out[0x70:0x74] == b"ceMc" and long(base + 0x20) == 0x74616773 and tags + size == length)
    pixels = long(made.addresses["in map bitmap data"] + 0x18)
    plain, places = bytes(range(32)), (0, 1, 2, 3, 4, 5, 6, 7)
    check("its picture swizzled", out[pixels:pixels + 32] == b"".join(plain[place * 4:place * 4 + 4] for place in places))
    instances = long(base)
    models = [index for index in range(long(base + 12)) if long(instances + index * 32) == 0x6d6f6465]
    check("its model with buffers", len(models) == 1 and long(base + 0x10) == 1 and long(long(base + 0x14) + 4) > base)
    level = made.where["reference"] - made.where["tag_data"] + base
    offset, bytes_, address = (long(level + place) for place in (0, 4, 8))
    check("its level at the end of the tag cache", address + bytes_ <= base + 0x1700000 and
          struct.unpack_from(">I", out, offset + 0x14)[0] == 0x73627370 and struct.unpack_from(">I", out, offset + 4)[0] == 1)
    (folder / "bitmaps.map").unlink()
    said = subprocess.run(["node", str(HERE / "cli.mjs"), "--custom", str(folder), "-o", str(folder / "none"), "--maps"],
                          capture_output=True, text=True)
    check("a map whose files are missing is left out", said.returncode == 1 and "bitmaps.map" in said.stdout)


def main():
    definitions, checks = TagDefinitions(), []

    def check(what, right):
        checks.append(right)
        print(("right: " if right else "WRONG: ") + what)

    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        source, files, wanted = folder / "maps", {}, {}
        source.mkdir()
        for seed, name in enumerate(("ui", "bloodgulch", "carousel", "a10"), 1):
            files[f"{name}.map"] = packed = Maker(seed, definitions).make()[1]
            (source / f"{name}.map").write_bytes(packed)
            wanted[f"{name}.map"] = unpacked(map_swap.Swapper(source / f"{name}.map", definitions).output())
        cli(source, "-o", folder / "out", "--maps")
        for name in files:
            check(f"{name} as map_swap.py turns it", unpacked((folder / "out" / name).read_bytes()) == wanted[name])
        cli(source, "-o", folder / "plain", "--maps", "--unpacked")
        check("not compressed", all((folder / "plain" / name).read_bytes() == wanted[name] for name in files))
        for number, start in enumerate((0, 0x02080000)):
            xbox_disc(folder / "disc.iso", files, start)
            cli(folder / "disc.iso", "-o", folder / f"disc{number}", "--maps")
            check(f"from a disc's image, the game's part at {start:#x}",
                  all((folder / f"disc{number}" / name).read_bytes() == (folder / "out" / name).read_bytes() for name in files))
        if shutil.which("hmount"):
            data, resources = bytes(range(256)) * 41, b"resources" * 100
            (folder / "Halo.bin").write_bytes(mac_binary(data, resources))
            cli(folder / "disc.iso", "-o", folder / "cds", "--game", folder / "Halo.bin", "--name", "Test")
            home = {"HOME": str(folder), "PATH": "/usr/bin:/bin:/usr/local/bin"}
            hfs("hmount", str(folder / "cds/Test.iso"), env=home)
            listed = hfs("hls", "-l", ":OpenCE Halo:", env=home).decode()
            check("the game with its type and resources", "APPL/HalO" in listed and f" {len(resources)} " in listed)
            hfs("hcopy", "-m", ":OpenCE Halo:Halo", str(folder / "back.bin"), env=home)
            back = (folder / "back.bin").read_bytes()
            check("the game's data and resources", back[128:128 + len(data)] == data and
                  back[128 + (len(data) + 127) // 128 * 128:][:len(resources)] == resources and back[73] & 0x20)
            same = True
            for name in files:
                hfs("hcopy", "-r", f":OpenCE Halo:maps:{name}", str(folder / "back.map"), env=home)
                same &= (folder / "back.map").read_bytes() == (folder / "out" / name).read_bytes()
            check("the maps on the disc", same)
            hfs("humount", env=home)
        shared = subprocess.run(["node", "--input-type=module", "-e", f"""
            import {{ shareOut }} from "{(HERE / 'src/maps.js').as_uri()}";
            const maps = Array.from({{ length: 30 }}, (_, index) => ({{ id: `m${{String(index).padStart(2, "0")}}`, size: 7 + index % 5 }}));
            const discs = shareOut(maps, 40, 10);
            const used = discs.map((disc, index) => disc.maps.reduce((sum, map) => sum + map.size, index ? 0 : 10));
            console.log(discs.flatMap(disc => disc.maps).length, Math.max(...used) <= 40);"""], capture_output=True, text=True, check=True).stdout
        check("maps shared out over CDs, none over its size", shared.split() == ["30", "true"])
        custom_edition(folder / "custom", check)
    before = (HERE / "src/layouts.json").read_text()
    subprocess.run([sys.executable, str(HERE / "make_layouts.py")], check=True, stdout=subprocess.DEVNULL)
    check("layouts.json is up to date", (HERE / "src/layouts.json").read_text() == before)
    return not all(checks)


if __name__ == "__main__":
    sys.exit(main())
