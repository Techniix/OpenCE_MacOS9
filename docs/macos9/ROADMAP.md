# Mac OS 9 port: roadmap

- [x] Compile the game's units for PowerPC with Retro68
- [x] Compile `port/retro_gl` and `port/retro_sdl/src/common.c` for PowerPC
- [ ] Compile `port/linux/src` for PowerPC (31 of 54 units)
- [x] OpenGL probe: write and build it
- [ ] Run the probe in EncoreOS with its ATI Radeon 3D card
- [ ] Reports from real Macs: Rage 128, Radeon, GeForce 2 MX and later
- [ ] Log every pixel shader the game uses (desktop build, with maps) and sort them by what a card can do
- [x] Big-endian map converter, checked against the game's structures and on made-up maps
- [ ] Convert the retail maps: nothing unreached, the validator clean on PowerPC
- [ ] Go through the game's code for byte order: bitfields, scripts' values, network messages, saved games
- [ ] Mac OS 9 platform base: files, time, memory, threads
- [ ] Link, and start with drawing and sound off
- [ ] Load `ui.map`; draw the main menu
- [ ] Blood Gulch, alone
- [ ] Fog, blob shadows, detail pass
- [ ] Open Transport; join a LAN game with a desktop OpenCE
- [ ] Test on real G3 and G4 machines
