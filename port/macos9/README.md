# Mac OS 9 (work in progress)

A build of OpenCE for Mac OS 9 on PowerPC (G3 and G4). It starts from
[OpenCE_Win9x](https://github.com/Techniix/OpenCE_Win9x), whose OpenGL 1.1
renderer (`port/retro_gl`), SDL layer (`port/retro_sdl`) and tag relocation
were written to be shared with it. It does not link or run yet.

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
| Compiling (`build.py`, `include/`) | All 518 game units (435 in `source/`, 83 in `port/linux/game`) compile with Retro68's gcc for PowerPC. Compiled only: nothing has run. |
| Linking | Not yet. The game's units call about 650 functions that nothing here defines (below). |
| Byte order | Not started (below). |
| Memory window | Not started: the maps' tags are linked to a fixed Xbox address, so they relocate at load, as in the Win9x build. |
| Window, input, sound | Not started: a Mac OS 9 backend for `port/retro_sdl`, or an existing SDL 2 for Classic. |
| Renderer | `port/retro_gl` compiles; it has not drawn anything here. |
| OpenGL probe (`probe/`) | Builds into a Mac application. Not run yet. |
| Network | Not started: Open Transport behind the platform layer's sockets. |

## Building

    python3 port/macos9/build.py              # build/macos9/obj, build/macos9/report.txt
    python3 port/macos9/build.py rasterizer   # only the units whose path contains this

It runs Retro68's `powerpc-apple-macos-gcc` from `RETRO68` (a toolchain
folder) or from the `ghcr.io/autc04/retro68` Docker image. The report lists
the first error of each unit that fails.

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

## What is left to link

The undefined functions, by what will provide them:

- Direct3D 8 (about 105): `port/retro_gl`.
- The platform layer's 23 units that do not compile yet want POSIX: threads
  and mutexes (11 of them), sockets, folders and `mmap`.
- DirectSound (about 40), files, threads, time and memory, XInput and XNet:
  the platform layer (`port/linux/src`) on a Mac OS 9 base.
- The MSVC string and wide-character functions, and the vendored musl maths:
  in the tree, not yet built here.
- 64-bit integer helpers and thread-local storage (`__divdi3`,
  `__emutls_get_address`): libgcc, or this build's own.

## Byte order

PowerPC is big-endian; the Xbox's maps are little-endian, and the game reads
its structures from them in place. The Nintendo 64 is big-endian too, and
[Halo 64](https://github.com/JackTulli/halo-64) (CC0) runs the same decompiled
game there from maps converted ahead of time: every field of every tag swapped
by its type (`tools/n64/convert.py`, `repack.py`, layouts from Invader's
definitions). The plan is the same method for the whole game, without what
that port leaves out to fit 8 MB (most AI, scripts, networking).

To check besides the maps:

- structures with bitfields, which gcc lays out from the other end;
- code that reads a value's bytes through a pointer of another size;
- network messages and saved games, which must stay little-endian to play
  with the other builds.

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

**Not confirmed for Mac OS 9.** Apple's table is for Mac OS X, and Mac OS
9.2.2 has OpenGL 1.2.4. The probe (above) answers it for each machine;
`retro_gl` already picks what it uses from the extension string.

`port/linux/src/nv2a_psh.c` decodes every texture stage and combiner setting,
so OpenCE's desktop build can log each shader the game uses with its maps
loaded. That list, with how often each is drawn, decides which to map by hand.

## References

| Project | Used for | Licence |
| --- | --- | --- |
| [Halo 64](https://github.com/JackTulli/halo-64) | Big-endian maps; gcc prefix; flat water | CC0 |
| [Halo Dreamcast](https://github.com/ZagTheWag-dev/halo-dreamcast) | No shaders: linear fog, blob shadows, a second pass for detail maps, particles | CC0 (`engine/LICENSE.md`) |
| [Half-Life for Mac OS 9](https://github.com/doctashay/xash3d-fwgs/tree/macos9) | Retro68 with SDL 2, DrawSprocket and InputSprocket in a large game | Check before reuse |
| [Ringworld](https://github.com/MangoFizz/ringworld) | How Halo PC drew "chicago" transparent shaders with fixed texture stages, on two units too | None found: read only |
| [Chimera](https://github.com/SnowyMouse/chimera) | Where Halo PC used fixed-function drawing (shadows, lens flares, detail objects) | GPL-3.0 |
