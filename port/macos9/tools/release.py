#!/usr/bin/env python3
"""What players download: OpenCE-MacOS9-<version>.zip.

    python3 port/macos9/tools/release.py [-o folder] [--probe OpenGLProbe.bin]

After build.py and converter/build.py --game. In it: the converter's page with
the game in it, a disk image of the game alone (for who has the maps already),
what to read first, and the licences. It holds nothing of the game's data: the
script looks, and stops where it finds any. Needs hfsutils."""

import argparse
import re
import subprocess
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILT = ROOT / "build/macos9"
FOLDER = "OpenCE Halo"
# (what is linked into the game: build/macos9/objects.txt)
LIBRARIES = {
    "expat": "COPYING", "kcp": "LICENSE", "monocypher": "LICENCE.md", "musl-math": "COPYRIGHT", "opus": "COPYING",
    "stb_vorbis": "LICENSE", "tomlc17": "LICENSE", "zlib": "LICENSE",
}


def version():
    return re.search(r'verUS,\s*"([^"]+)"', (ROOT / "port/macos9/halo.r").read_text())[1]


def plain(markdown):
    """a text for SimpleText and Notepad"""
    text = re.sub(r"^#+ ", "", markdown, flags=re.M)
    text = re.sub(r"\[([^\]]+)\]\((https?://[^)]+)\)", r"\1 (\2)", text)
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)
    return text.replace("`", "").replace("**", "").replace("    python3", "  python3")


def licences():
    used = set(re.findall(r"third_party/([^/]+)/", (BUILT / "objects.txt").read_text()))
    if used != set(LIBRARIES):
        raise SystemExit(f"release: the libraries linked are not those listed: {sorted(used ^ set(LIBRARIES))}")
    parts = [
        "OpenCE for Mac OS 9 is free software under the GNU Affero General Public License, version 3, which is at the "
        "end. Its source: https://github.com/Techniix/OpenCE_MacOS9\n\n"
        "It is not made, supported or endorsed by Microsoft, Bungie or Halo Studios. Halo is a trademark of Microsoft. "
        "No part of the game's data is in it.\n\n"
        "In the converter's page: the maps' layouts are from Invader (https://github.com/SnowyMouse/invader), GNU "
        "General Public License, version 3. Its letters are Overpass, by Red Hat, SIL Open Font License 1.1.\n\n"
        "In the game: the libraries below, and Retro68's runtime (newlib and libgcc, with GCC's runtime exception; "
        "https://github.com/autc04/Retro68)."
    ]
    for name, file in sorted(LIBRARIES.items()):
        text = (ROOT / "port/third_party" / name / file).read_text(errors="replace").strip()
        parts.append(f"---------- {name}\n\n{text}")
    parts.append("---------- Overpass\n\n" + (ROOT / "port/assets/fonts/Overpass-OFL.txt").read_text().strip())
    parts.append("---------- OpenCE for Mac OS 9\n\n" + (ROOT / "LICENSE").read_text().strip())
    return "\n\n\n".join(parts) + "\n"


def disk(path, readme, probe):
    def run(*command):
        subprocess.run([str(part) for part in command], check=True, stdout=subprocess.DEVNULL)

    path.write_bytes(bytes(24 << 20))
    run("hformat", "-l", "OpenCE Halo", path)
    run("hmount", path)
    run("hmkdir", f":{FOLDER}:")
    run("hmkdir", f":{FOLDER}:maps:")
    run("hcopy", "-m", BUILT / "Halo.bin", f":{FOLDER}:Halo")
    if probe:
        run("hcopy", "-m", probe, f":{FOLDER}:OpenGL Probe")
    run("hcopy", "-t", readme, f":{FOLDER}:Read Me")
    run("hattrib", "-t", "TEXT", "-c", "ttxt", f":{FOLDER}:Read Me")
    run("humount")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("-o", "--output", type=Path, default=BUILT)
    parser.add_argument("--probe", type=Path, help="the OpenGL probe's MacBinary file, to put beside the game")
    arguments = parser.parse_args()
    name = f"OpenCE-MacOS9-{version()}"
    page = BUILT / "Halo Disc to Mac.html"
    if not page.exists() or page.stat().st_mtime < (BUILT / "Halo.bin").stat().st_mtime:
        raise SystemExit("release: the converter's page is older than the game: "
                         "python3 port/macos9/converter/build.py --game build/macos9/Halo.bin")
    guide = plain((ROOT / "docs/macos9/TESTING.md").read_text())
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        (folder / "guide").write_text(guide.encode("ascii", "replace").decode())
        disk(folder / "disk", folder / "guide", arguments.probe)
        files = {
            "Read me first.txt": guide.replace("\n", "\r\n").encode(),
            "Halo Disc to Mac.html": page.read_bytes(),
            "OpenCE Halo without maps.dsk": (folder / "disk").read_bytes(),
            "Licences.txt": licences().replace("\n", "\r\n").encode(),
        }
    # (a map's header, either way round, for the Xbox's versions and Halo PC's)
    for file, data in files.items():
        for match in re.finditer(rb"head|daeh", data):
            if data[match.start() + 2044:match.start() + 2048] in (b"foot", b"toof"):
                raise SystemExit(f"release: a map of the game is in {file}")
    path = arguments.output / f"{name}.zip"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for file, data in files.items():
            archive.writestr(f"{name}/{file}", data)
    print(f"{path}: {path.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
