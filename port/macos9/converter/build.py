#!/usr/bin/env python3
"""Makes the converter: one page that works by itself, from a disk or a site.

    python3 port/macos9/converter/build.py [--game build/macos9/Halo.bin] [-o file.html]

With --game the page has the game in it, and puts it on the discs it makes.
The page holds everything it uses (its scripts, letters and icon) and asks
the network for nothing.
"""

import argparse
import base64
import gzip
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
WORKER = ["convert.js", "custom_edition.js", "zlib.js", "worker.js"]
PAGE = ["convert.js", "custom_edition.js", "disc.js", "finder.js", "hfs.js", "maps.js", "jobs.js", "page.js"]


def module(name):
    """a module's text without what joins it to the others (they share one scope)"""
    text = (HERE / "src" / name).read_text(encoding="utf-8")
    text = re.sub(r"^import .*?;\n", "", text, flags=re.M | re.S)
    return re.sub(r"^export ", "", text, flags=re.M)


def data(path, kind):
    return f"data:{kind};base64,{base64.b64encode(path if isinstance(path, bytes) else path.read_bytes()).decode()}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", type=Path, help="the game (build.py's Halo.bin)")
    parser.add_argument("-o", "--output", type=Path, default=ROOT / "build/macos9/Halo Disc to Mac.html")
    args = parser.parse_args()
    layouts = (HERE / "src/layouts.json").read_text().strip()
    wasm = base64.b64encode((HERE / "src/custom_edition.wasm").read_bytes()).decode()
    worker = "\n".join(module(name) for name in WORKER) + f"\nwork({layouts}, Uint8Array.from(atob(\"{wasm}\"), letter => letter.charCodeAt(0)));\n"
    game = data(gzip.compress(args.game.read_bytes(), 9, mtime=0), "application/gzip") if args.game else ""
    script = "\n".join(["\"use strict\";", "(() => {", f"const WORKER = {json.dumps(worker)};", f"const GAME = {json.dumps(game)};",
                        *[module(name) for name in PAGE], "})();"]).replace("</script", "<\\/script")
    fonts = "\n".join(f"@font-face {{ font-family: Overpass; font-weight: {weight}; "
                      f"src: url({data(HERE / f'fonts/overpass-latin-{weight}-normal.woff2', 'font/woff2')}) format(\"woff2\"); }}"
                      for weight in (400, 700, 900))
    page = (HERE / "src/page.html").read_text(encoding="utf-8")
    for name, value in (("icon", data(ROOT / "port/assets/icon/opence-icon-256.png", "image/png")), ("fonts", fonts),
                        ("style", (HERE / "src/style.css").read_text(encoding="utf-8")),
                        ("with-game", ", with the game on them" if args.game else ""), ("script", script)):
        page = page.replace("{{" + name + "}}", value)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(page, encoding="utf-8")
    print(f"{args.output}: {args.output.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
