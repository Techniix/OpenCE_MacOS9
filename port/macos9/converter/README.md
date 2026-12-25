# Halo Disc to Mac

The maps of the Xbox disc have to be converted before a Power Mac can play
them: a PowerPC reads a number's bytes in the opposite order. This does it,
from the disc's image to CDs that Mac OS 9 opens, with the game on them.

**The page** (`Halo Disc to Mac.html`) is one file that opens in a current
Chrome, Edge, Firefox or Safari, from a disk or a web site. It reads an image
of the disc (`.iso`, a whole disc's or the game's part), its `maps` folder or
some of its files, converts the maps it is told to, and makes

- as many CDs as they take (HFS images to burn: the menus, the game and the
  multiplayer maps on the first),
- or one disk image, or only the map files.

Everything happens in the browser. Nothing is sent anywhere: the page asks the
network for nothing.

**Halo Custom Edition maps** are turned into maps of the Xbox's kind on the
way, with what they use of `bitmaps.map`, `sounds.map` and `loc.map` inside:
textures swizzled, vertices compressed, sounds as Xbox ADPCM. They go in a
`custom_maps` folder. A map fits when its tags, models and largest level are
23 MB or less together, and the converted file 278 MB or less; what does not is
left out, with the reason. `--custom folder` does it on the command line, and
`--texture-size 256` makes large textures smaller for older cards.

**The command line** does the same, with Node.js 18 or later:

    node port/macos9/converter/cli.mjs halo.iso -o out --game build/macos9/Halo.bin
    node port/macos9/converter/cli.mjs --help

## Making the page

    python3 port/macos9/converter/build.py --game build/macos9/Halo.bin

Without `--game` the page makes discs of maps alone. A page with the game in it
is the game's program and no part of its data, which comes from the player's
own disc.

## Its parts

| File | |
| --- | --- |
| `src/convert.js` | A map turned round: `../tools/map_swap.py`, in JavaScript |
| `src/layouts.json` | Where the numbers are, by `make_layouts.py`, from Invader's tag definitions (GPL-3.0) and the game's own widths |
| `custom_edition/` | A Custom Edition map to one of the Xbox's kind, in C, with the game's own loader; `build_wasm.py` makes `src/custom_edition.wasm` (clang, wasi-libc) |
| `src/custom_edition.js` | What runs it |
| `src/finder.js` | What the Finder shows: windows, icons, and read-mes for SimpleText |
| `src/disc.js` | The files of an Xbox disc's image |
| `src/hfs.js` | A Mac OS standard volume, with types, creators and resources |
| `src/jobs.js`, `src/maps.js` | What is put on which disc; the maps' names |
| `src/zlib.js`, `src/worker.js` | The browser's own zlib; a map in a thread of its own |
| `src/page.html`, `src/style.css`, `src/page.js` | The page |
| `fonts/` | Overpass (Red Hat, SIL Open Font License: `../../assets/fonts/Overpass-OFL.txt`), from Fontsource |

`test_converter.py` checks them without game data, against `map_swap.py` and
hfsutils. `../tools/xbox_to_custom_edition.py` makes a Custom Edition map from one
of the Xbox's, to try the way back. All 24 maps of the retail disc come out the same from both.
