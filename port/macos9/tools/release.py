#!/usr/bin/env python3
"""What players download, two files:

    python3 port/macos9/tools/release.py [-o folder] [--probe OpenGLProbe.bin]

- Halo-Disc-to-Mac-<version>.zip, for any computer: the converter's page, which
  makes CDs with the game and the player's own maps on them
- OpenCE-Halo-<version>.sit, for the Mac itself: the game's folder alone, which
  StuffIt Expander opens (tools/stuffit.mjs)

After build.py and converter/build.py --game. Neither holds anything of the
game's data: the script looks, and stops where it finds any. Needs Node.js."""

import argparse
import re
import subprocess
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILT = ROOT / "build/macos9"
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


def ascii_only(text):
    for letter, plainer in (("\u00a9", "(C)"), ("\u2018", "'"), ("\u2019", "'"), ("\u201c", '"'), ("\u201d", '"'), ("\u2013", "-"), ("\u2014", "-"), ("\f", "")):
        text = text.replace(letter, plainer)
    return text.encode("ascii", "replace").decode()


def licences():
    """titles and texts"""
    used = set(re.findall(r"third_party/([^/]+)/", (BUILT / "objects.txt").read_text()))
    if used != set(LIBRARIES):
        raise SystemExit(f"release: the libraries linked are not those listed: {sorted(used ^ set(LIBRARIES))}")
    about = (
        "OpenCE for Mac OS 9 is free software under the GNU Affero General Public License, version 3. Its source: "
        "https://github.com/Techniix/OpenCE_MacOS9\n\n"
        "It is not made, supported or endorsed by Microsoft, Bungie or Halo Studios. Halo is a trademark of Microsoft. "
        "No part of the game's data is in it.\n\n"
        "In the converter's page: the maps' layouts are from Invader (https://github.com/SnowyMouse/invader), GNU "
        "General Public License, version 3. Its letters are Overpass, by Red Hat, SIL Open Font License 1.1.\n\n"
        "In the game: the libraries listed beside this, and Retro68's runtime (newlib and libgcc, with GCC's runtime "
        "exception; https://github.com/autc04/Retro68).")
    libraries = [f"---------- {name}\n\n" + (ROOT / "port/third_party" / name / file).read_text(errors="replace").strip()
                 for name, file in sorted(LIBRARIES.items())]
    libraries.append("---------- Overpass (the converter's page)\n\n" + (ROOT / "port/assets/fonts/Overpass-OFL.txt").read_text().strip())
    texts = [("About the licences", about), ("Libraries", "\n\n\n".join(libraries)),
             ("GNU AGPL 3", (ROOT / "LICENSE").read_text().strip())]
    return [(title, ascii_only(text)) for title, text in texts]


def for_simpletext(texts, most=30000):
    """SimpleText opens 32 KB: longer texts in parts, cut between paragraphs"""
    for title, text in texts:
        parts = [""]
        for paragraph in text.split("\n\n"):
            if len(parts[-1]) + len(paragraph) > most:
                parts.append("")
            parts[-1] += paragraph + "\n\n"
        for number, part in enumerate(parts, 1):
            yield (f"{title}, part {number}" if len(parts) > 1 else title), part


def check(name, data):
    # (a map's header, either way round, for the Xbox's versions and Halo PC's)
    for match in re.finditer(rb"head|daeh", data):
        if data[match.start() + 2044:match.start() + 2048] in (b"foot", b"toof"):
            raise SystemExit(f"release: a map of the game is in {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("-o", "--output", type=Path, default=BUILT)
    parser.add_argument("--probe", type=Path, help="the OpenGL probe's MacBinary file, to put beside the game")
    arguments = parser.parse_args()
    page, game = BUILT / "Halo Disc to Mac.html", BUILT / "Halo.bin"
    if not page.exists() or page.stat().st_mtime < game.stat().st_mtime:
        raise SystemExit("release: the converter's page is older than the game: "
                         "python3 port/macos9/converter/build.py --game build/macos9/Halo.bin")
    texts = licences()
    check("the game", game.read_bytes())
    check("the page", page.read_bytes())

    archive = arguments.output / f"OpenCE-Halo-{version()}.sit"
    with tempfile.TemporaryDirectory() as folder:
        command = ["node", ROOT / "port/macos9/tools/stuffit.mjs", game, archive]
        if arguments.probe:
            command += ["--probe", arguments.probe]
        for number, (title, text) in enumerate(for_simpletext(texts)):
            path = Path(folder) / str(number)
            path.write_text(text)
            command += ["--licence", f"{title}={path}"]
        subprocess.run([str(part) for part in command], check=True)

    name = f"Halo-Disc-to-Mac-{version()}"
    guide = ascii_only(plain((ROOT / "docs/macos9/TESTING.md").read_text()))
    path = arguments.output / f"{name}.zip"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as packed:
        packed.writestr(f"{name}/Halo Disc to Mac.html", page.read_bytes())
        packed.writestr(f"{name}/Read me first.txt", guide.replace("\n", "\r\n"))
        packed.writestr(f"{name}/Licences.txt", "\n\n\n".join(text for _, text in texts).replace("\n", "\r\n"))
    print(f"{path}: {path.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
