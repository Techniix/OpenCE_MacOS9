# OpenCE for Mac OS 9: testing on a real Mac

This is an early build. It has run on Mac OS 9.2.2 in an emulator with an ATI Radeon, and on no real Mac yet. Every report helps, also one that says it did not start.

## What it needs

- A PowerPC G3 or G4 (no AltiVec needed)
- Mac OS 9.0 to 9.2.2 (8.6 may do; not tried)
- 256 MB of memory, or virtual memory turned on to make up for it
- A 3D card with 16 MB of video memory or more, and OpenGL 1.2 or later (Mac OS 9.1 and later have it)
- 350 MB free on the hard disk beside the maps
- The game's maps, converted for the Mac (below)

## Installing

1. Copy the folder to the hard disk. The game cannot run from a CD, as it writes beside itself.
2. Put the converted maps in the folder named maps: ui.map, and the levels wanted.
3. Quit other programs, and open Halo.

The first start takes longer, and so does the first start of each level.

## Converting the maps

The maps of the Xbox game, from your own disc, are converted on any computer with Python 3 and numpy:

    python3 port/macos9/tools/map_swap.py maps/*.map -o converted

Maps of Halo PC or Custom Edition do not work.

## Keys

- Move: W A S D. Look: the mouse. Jump: Space. Crouch: Left Control or C
- Fire: the mouse button. Grenade: G. Melee: F. Reload: R. Zoom: Z
- Switch weapon: 1. Switch grenade: X. Action (pick up, enter, open): E. Flashlight: Q
- Pause: Escape. Quit: Command-Q

A mouse with one button does for all of it. In the menus, use the arrow keys, Return and Escape, or the mouse.

## Settings

Many are in the game's menus. All are in config.toml, which the game writes beside itself, to edit with SimpleText while the game is not running. There, display.resolution is the line that starts with resolution under [display]:

- display.resolution: "640x480" to begin with. "800x600" and "1024x768" are sharper and slower
- display.mode: "fullscreen", or "windowed" to run in a window of the desktop
- display.texture_memory: 0 uses what the card says it has. Try 8 when textures make it stutter
- display.show_fps: true shows frames a second
- audio.reverb: true has the echo of rooms, for a fast G4

Delete config.toml to begin again.

A text file named init.txt beside Halo with this line starts Blood Gulch without the menus:

    map_name levels\test\bloodgulch\bloodgulch

## Known faults

- It is slow in the campaign's larger scenes.
- Fog, object shadows and the finest surface detail are missing or simpler than on the Xbox. Water is flat.
- Movies are skipped.
- No play over a network yet, only on one Mac. No gamepads.
- Saved games are only for the Mac version.

## What to try

1. Does it start? If not, what does the Mac show?
2. The main menu: the picture, the text, the pointer.
3. Blood Gulch: walk, look around, fire. Does it look right? Is the sound right, or does it break up?
4. The Pillar of Autumn from the menu, to the first fight, past a checkpoint.
5. Pause, quit to the menu, start another level.
6. Command-Q: does the desktop come back as it was, at its own size?
7. Start again and load the saved game.
8. If all is well: 800x600, a longer game, other levels.

## What to send

- The Mac's model, processor speed and memory, its graphics card and Mac OS version
- "Halo Log.txt" and "debug.txt" from the folder, copied before the next start, which begins them anew
- What went wrong, and what was on the screen (a photo is fine)
- If Halo does not start, or colors or textures are wrong: open OpenGL Probe, and send the "OpenGL Probe.txt" it writes

The log says every ten seconds how fast the game runs and where the time goes, so a few minutes in one level are already of use.
