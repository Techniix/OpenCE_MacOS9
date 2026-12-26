# OpenCE for Mac OS 9: testing on a real Mac

This is a test version. It has run on Mac OS 9.2.2 in an emulator with an ATI Radeon, and on no real Mac yet: yours may be the first. Every report helps, also one that says it did not start.

You need the Xbox game's disc, or an image of it. No part of the game's data comes with this.

## What it needs

- A PowerPC G3 or G4 (no AltiVec needed)
- Mac OS 9.0 to 9.2.2 (8.6 may do; not tried)
- 256 MB of memory, or virtual memory turned on to make up for it
- A 3D card with 16 MB of video memory or more, and OpenGL 1.2 or later (Mac OS 9.1 and later have it)
- 350 MB free on the hard disk beside the maps
- The game's maps, converted for the Mac (below)

## Installing

1. On another computer, open "Halo Disc to Mac.html" in Chrome, Edge, Firefox or Safari, and give it an image of your disc. It makes CDs with the game and the maps on them (or one disk image).
2. On the Mac, copy the OpenCE Halo folder to the hard disk. The game cannot run from a CD, as it writes beside itself.
3. Quit other programs, and open Halo.

If your Mac has the maps already, "OpenCE-Halo-0.3b2.sit" is all you need: the game's folder alone. Copy it to the Mac and open it with StuffIt Expander, which comes with Mac OS 9. Then put your maps in its maps folder.

The first start takes longer, and so does the first start of each level.

## Converting the maps

The maps of the Xbox game, from your own disc, are converted on any computer with a browser: "Halo Disc to Mac.html" (built from `port/macos9/converter`) takes the disc's image or its maps folder, and makes CDs, a disk image or the map files. Everything happens on that computer; nothing is sent anywhere. Opened from a CD, the game asks to be copied to the hard disk.

With Python 3 and numpy instead:

    python3 port/macos9/tools/map_swap.py maps/*.map -o converted

Maps of Halo PC's retail version and of the Master Chief Collection do not work.

### Custom Edition maps

"Halo Disc to Mac.html" converts these too: "Add Halo Custom Edition maps", with the maps wanted and the bitmaps.map, sounds.map and loc.map of the same Halo Custom Edition folder. They go in a folder named custom_maps, beside maps, and show in the game's map lists under their own names.

- A map can be converted when its tags, its models and its largest level together are 23 MB or less. The page says which are not, and why.
- The page can make textures smaller, for cards of 16 MB.
- To play one over the network, each Mac needs the converted map and each PC the original of the same version. Macs do not send maps to other players or fetch them.

## Keys

- Move: W A S D. Look: the mouse. Jump: Space. Crouch: Left Control or C
- Fire: the mouse button. Grenade: G. Melee: F. Reload: R. Zoom: Z
- Switch weapon: 1. Switch grenade: X. Action (pick up, enter, open): E. Flashlight: Q
- Pause: Escape. Quit: Command-Q

A USB gamepad works too, as the Xbox's: sticks, triggers and buttons. If its buttons are not where they should be, change them in the game's controller settings, and send "Halo Log.txt" with the pad's name.

A mouse with one button does for all of it. In the menus, use the arrow keys, Return and Escape, or the mouse.

## Settings

Many are in the game's menus. All are in config.toml, which the game writes beside itself, to edit with SimpleText while the game is not running. There, display.resolution is the line that starts with resolution under [display]:

- display.resolution: "640x480" to begin with. "800x600" and "1024x768" are sharper and slower
- display.mode: "fullscreen", or "windowed" to run in a window of the desktop
- display.old_card_detail: "auto" chooses by the processor and the card. "full", "reduced" and "low" say which: low leaves out grass, shadows, most reflections and distant small things, and draws simpler trees and people far off
- display.texture_memory: 0 uses what the card says it has. Try 8 when textures make it stutter
- display.show_fps: true shows frames a second
- audio.reverb: true has the echo of rooms, for a fast G4

Delete config.toml to begin again.

A text file named init.txt beside Halo with this line starts Blood Gulch without the menus:

    map_name levels\test\bloodgulch\bloodgulch

## Known faults

- It is slow in the campaign's larger scenes.
- The finest surface detail and the drifting layers of mist are missing, reflections are plain, and water is flat. At low detail objects cast no shadows.
- Movies are skipped.
- Custom Edition maps are new: only maps made for testing were tried, none by other people yet.
- Network play (Multiplayer, System Link) is new: slayer, races, vehicles and co-op were played between test builds on one computer, not yet between real machines.
- Saved games are only for the Mac version.

## The benchmark

"Halo Benchmark" is a document in the game's folder. Opened, it starts Halo to measure this Mac and to play a few scenes by itself, in 5 to 20 minutes. Leave the Mac alone until it says it is done; Command-Q stops it. It writes one text file beside the game, "Halo Report.txt":

- the Mac's model, processor, memory, screen, Mac OS version, and the extensions of its graphics card, OpenGL, USB and network with their versions
- the speed of the processor, the memory, the disk and the card, and whether the card draws what the game relies on
- for each scene, how long every frame took and what for, and a small picture of it
- the game's log

It holds no names, files or settings of yours, and nothing is sent anywhere by itself. The scenes are of the maps that are installed: Blood Gulch, Sidewinder, and Halo, Truth and Reconciliation, 343 Guilty Spark, Keyes and The Pillar of Autumn of the campaign. The more of them are there, the more it tells. Without any maps it measures the Mac and its card alone, in two minutes: that helps too, and needs no disc of the game.

If the Mac stops or crashes meanwhile, open Halo Benchmark again: it goes on after the scene that stopped it, and the report says which that was.

## What to try

1. Does it start? If not, what does the Mac show?
2. The main menu: the picture, the text, the pointer.
3. Blood Gulch: walk, look around, fire. Does it look right? Is the sound right, or does it break up?
4. The Pillar of Autumn from the menu, to the first fight, past a checkpoint.
5. Pause, quit to the menu, start another level.
6. Command-Q: does the desktop come back as it was, at its own size?
7. Start again and load the saved game.
8. A Custom Edition map: which one, does it convert, does it look and play right?
9. With a second Mac or a PC with OpenCE on the same network: Multiplayer, System Link, one creates a game and the other joins.
10. Command-Tab to the Finder and back while playing.
11. If all is well: 800x600, a longer game, other levels.

## What to send

First of all "Halo Report.txt", which Halo Benchmark writes: open a report at https://github.com/Techniix/OpenCE_MacOS9/issues (New issue, "Report from a Mac"), drag it there and say in a few words how the game played. If the benchmark does not run, or something else went wrong:

- The Mac's model, processor speed and memory, its graphics card and Mac OS version
- "Halo Log.txt" and "debug.txt" from the folder, copied before the next start, which begins them anew
- What went wrong, and what was on the screen (a photo is fine)
- Never the maps or other files of the game
- If Halo does not start, or colors or textures are wrong: open OpenGL Probe, and send the "OpenGL Probe.txt" it writes

The log says every ten seconds how fast the game runs and where the time goes, so a few minutes in one level are already of use.
