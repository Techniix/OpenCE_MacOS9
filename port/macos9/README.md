# Mac OS 9 (work in progress)

A build of OpenCE for Mac OS 9 on PowerPC (G3 and G4). It starts from
[OpenCE_Win9x](https://github.com/Techniix/OpenCE_Win9x), whose OpenGL 1.1
renderer (`port/retro_gl`), SDL layer (`port/retro_sdl`) and tag relocation
were written to be shared with it.

It runs on Mac OS 9.2.2: the menus, the campaign, multiplayer maps on one
machine and saved profiles, with the keyboard, the mouse, sound and Apple's
OpenGL on an ATI Radeon. **So far only in EncoreOS, whose Radeon is emulated;
not on a Mac yet.** There it draws Blood Gulch at 10 to 18 frames a second and
the campaign's larger scenes at 2 to 6. [Testing on a real
Mac](../../docs/macos9/TESTING.md) says what is wanted.

A frame of Blood Gulch takes 18 million PowerPC instructions, one of the Pillar
of Autumn seen from outside 62 million (counted in the emulator): what a Mac
makes of that is not measured.

## Target and testing

**The target is real hardware: G3 and G4 Macs on Mac OS 9.** Development and
day-to-day testing are in [EncoreOS](https://github.com/Techniix/EncoreOS),
which runs Mac OS 9.2.2 with Apple's own ATI drivers on an emulated Radeon
(R100). So:

- nothing here may depend on EncoreOS (its Bridge, hypercalls or native
  x86-64 side): only what Mac OS 9 and its drivers have;
- AltiVec stays optional, as a G3 has none;
- what works in EncoreOS is not yet known to work on a Mac: its emulated card
  is one card (no Rage 128, no GeForce), and its speed says nothing about a
  G3's or G4's. Frame rates, memory use and each family of cards need real
  machines before a release.

## Status

| Part | State |
| --- | --- |
| Building (`build.py`) | All 755 units compile and link with Retro68 into `Halo.bin` (MacBinary) and `Halo.dsk`: 12 MB of code, 34 MB of data. |
| Byte order | The 24 retail maps convert, and the game's tag validator finds nothing to correct in them on a big-endian PowerPC. The game plays the same on x86 and PowerPC, tick by tick, on every campaign level but one (`a30`: one bullet's direction, in its last digit). |
| Files, memory, threads, clocks (`src/`) | Work on 9.2.2, with 256 MB of memory or more. |
| Window, keyboard, mouse, OpenGL, sound (`port/retro_sdl/src/macos9.c`) | Work on 9.2.2. The game takes a mode of the screen of its own (640x480 to begin with) with DrawSprocket, and the desktop comes back as it was. Sound was recorded from the emulator and is whole but for short gaps while levels load. Switching to other programs has not been tried. No gamepads. |
| Renderer (`port/retro_gl`) | The main menu comes out the same from the x86 and PowerPC builds. It draws the same through ATI's OpenGL 1.1 (two texture units, `GL_EXT_texture_env_combine`, a depth buffer of 32 bits, no stencil). It transforms vertices on the processor, with code made for each pair of shaders, and keeps a frame's textures within the card's memory. |
| Network | A machine alone, for games on one machine. Messages and saved games are in PowerPC's byte order, so not yet for play with other builds. Open Transport is not started. |
| Movies (Bink) | Skipped. |
| OpenGL probe (`probe/`) | Runs on 9.2.2; its report for a Radeon is what the renderer was fitted to. |

## Running it

On a disk that can be written, with 350 MB free beside the maps, a folder with:

    Halo                the application, from Halo.dsk
    maps/               converted maps (below): ui.map, and the levels wanted

The machine needs Mac OS 8.6 or later, OpenGL and an accelerated card,
and 256 MB of memory: the application takes 64 to 96 MB, and 88 MB more of
what no program has. It writes `config.toml` (its settings), `Saved Games`
and `Halo Log.txt` beside itself; the log is what to send with a report. A
file named `init.txt` beside it with a line such as

    map_name levels\test\bloodgulch\bloodgulch

starts that level without the menus.

## Building

    python3 port/macos9/build.py              # build/macos9/obj, build/macos9/report.txt
    python3 port/macos9/build.py rasterizer   # only the units whose path contains this

It runs Retro68's `powerpc-apple-macos-gcc` from `RETRO68` (a toolchain
folder) or from the `ghcr.io/autc04/retro68` Docker image. The report lists
the first error of each unit that fails. `python3
port/macos9/tools/check_room.py` then checks that the linker gave each shared
variable its room, which it does not always.

The OpenGL probe is a program of its own:

    docker run --rm -v "$PWD:/src" -w /src --entrypoint sh ghcr.io/autc04/retro68 -c '
      cmake -S port/macos9/probe -B build/macos9/probe \
        -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/powerpc-apple-macos/cmake/retroppc.toolchain.cmake
      cmake --build build/macos9/probe'

It makes `OpenGLProbe.dsk` (a disk image) and `OpenGLProbe.bin` (MacBinary).
Run on Mac OS 9, it writes `OpenGL Probe.txt` beside itself: the card, its
extensions and texture units, and small drawings read back to see that each
texture combiner draws what it should. Copy it to a disk that can be written
before running it.

## Testing without a Mac

Three ways, all under Linux with qemu-user. None is Mac OS 9.

**The Mac application itself**, in a Toolbox as small as it needs:

    python3 port/macos9/tools/mac_run.py <folder with maps> 120

`mac_run.c` loads `Halo.pef` and has the 87 functions it imports, over Linux's
files, with the Mac's limits kept (the partition, the 1 MB stack, names of 31
characters, one writer to a file). `MAC_RUN_KEYS` presses keys. A fault is
reported with the functions it is in.

**The game for PowerPC Linux and x86**, from the same source, to compare:

    python3 port/macos9/tools/bench_game.py            # ppc and x86

With `HALO_NULL_RENDERER=1`, `HALO_FIXED_STEP=1` and `HALO_STATE_TRACE=<file>`
each writes the state of every object and the random numbers' seed at every
tick; the first line that differs is where the two builds part.
`HALO_STATE_TRACE_DETAIL="<first tick> <last tick>"` adds the objects' bytes.

**What it draws**: `gl_recorder.c` stands in for OpenGL (in `mac_run`, and in
`bench_game.py --retro`'s programs) and writes the calls down; `gl_replay.c`
draws them with Mesa:

    HALO_GL_RECORD=menu.rec HALO_GL_RECORD_FRAMES="60 60" python3 port/macos9/tools/mac_run.py <folder> 60
    gl_replay menu.rec 1024 768 menu-%ld.ppm

## Byte order

PowerPC is big-endian; the Xbox's maps are little-endian, and the game reads
its structures from them in place. So maps are converted ahead of time:

    python3 port/macos9/tools/map_swap.py --check maps/*.map          # only report
    python3 port/macos9/tools/map_swap.py maps/*.map -o big_endian    # write

It needs Python 3 and numpy, and your own maps from the Xbox game. It turns
every number round where it is and moves nothing, so the game's loader,
validator and relocation work on the result as they are. Bitmaps' pixels and
sounds' samples stay little-endian, for the code that decodes them.

[Halo 64](https://github.com/JackTulli/halo-64) (CC0) showed the way: the
Nintendo 64 is big-endian too and runs the same decompiled game. Its converter
rebuilds each map without what does not fit there (most AI, scripts,
networking); this one keeps everything.

The layouts are Invader's tag definitions, put right where the game's own
structures differ:

    python3 port/macos9/tools/check_layouts.py   # 332 structures, 22,681 members: none differ

`layout_fixes.json` has what it found: numbers that Invader has as padding,
and fields that the game reads narrower or wider.

How it is tested, without game data:

    python3 port/macos9/tools/test_map_swap.py --runs 20

makes maps with a tag of every group full of random numbers, converts them,
and checks every number, every byte that should not move, and that converting
twice gives the original. It also runs the game's own tag validator on the
original on x86 and on the converted map on a big-endian PowerPC
(`tools/bench.py`: PowerPC Linux under qemu-user), which must say the same.
Retail maps are the better test:

    python3 port/macos9/tools/bench.py validate --strict big_endian/bloodgulch.map

All 24 of the Xbox game's maps give 0 corrections, as the originals do on x86.
What the converter reports as not reached in them (1 to 25 KB a map) is what
the tools that made the maps left between structures to align them.

In the game's code, bitfields, scripts' values, packed messages and the pixels
it draws itself follow the machine's order or are swapped
(`port/include/halo_byte_order.h`). Still to do: network messages, saved games
and profiles in the other builds' order, to play with them.

## Renderer: texture combiners

`port/retro_gl` runs the Xbox's register combiners on the processor for each
vertex and multiplies the textures in, which is exact for simple shaders and
approximate for the rest. Where a card has them, these would do more of it on
the card:

| Extension | Cards (Apple's table, for Mac OS X) |
| --- | --- |
| `GL_ARB_texture_env_combine` | all |
| `GL_ARB_texture_env_dot3` | Radeon, GeForce 2 MX and later |
| `GL_NV_register_combiners` | GeForce 2 MX and later: the closest to the Xbox's own |

Apple's table is for Mac OS X. On Mac OS 9.2.2 the Radeon's driver (OpenGL
1.1, ATI 6.42) has `GL_EXT_texture_env_combine` and none of the others. The
probe (above) answers it for each machine;
`retro_gl` already picks what it uses from the extension string.

`port/linux/src/nv2a_psh.c` decodes every texture stage and combiner setting,
so OpenCE's desktop build can log each shader the game uses with its maps
loaded. That list, with how often each is drawn, decides which to map by hand.

## References

| Project | Used for | Licence |
| --- | --- | --- |
| [Halo 64](https://github.com/JackTulli/halo-64) | Big-endian maps; gcc prefix; flat water | CC0 |
| [Invader](https://github.com/SnowyMouse/invader) | The tags' layouts, read from a clone, not copied | GPL-3.0 |
| [Halo Dreamcast](https://github.com/ZagTheWag-dev/halo-dreamcast) | No shaders: linear fog, blob shadows, a second pass for detail maps, particles | CC0 (`engine/LICENSE.md`) |
| [Half-Life for Mac OS 9](https://github.com/doctashay/xash3d-fwgs/tree/macos9) | Retro68 with SDL 2, DrawSprocket and InputSprocket in a large game | Check before reuse |
| [Ringworld](https://github.com/MangoFizz/ringworld) | How Halo PC drew "chicago" transparent shaders with fixed texture stages, on two units too | None found: read only |
| [Chimera](https://github.com/SnowyMouse/chimera) | Where Halo PC used fixed-function drawing (shadows, lens flares, detail objects) | GPL-3.0 |
