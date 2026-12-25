# DOOM on the BG05 e-badge

Real DOOM with sound effects and music on a cheap round Bluetooth badge: the original engine playing E1M1 on a
240×240 screen, a JieLi AC7076A6 at 288 MHz and 2 MiB of flash.

![Screenshots](screenshots.png)

This repository holds only the port. The build script downloads everything else from public sources, with pinned
commits and checksums. There is no vendor firmware, no game data and no ready-made image in here.

## Will it work on my badge?

| Badge | |
|---|---|
| BG05, board `LJ733_MB_V1.5`, 2 MiB flash, stock firmware **V35924** | Works. Played on one badge, 25 December 2026 |
| BG02, stock firmware V35922 | **No, do not install it.** Same board, but its flash is laid out differently: the game data would overwrite the last 4 KB of its settings area. See [Porting](#porting) |
| Anything else (E87, DG01, BJ-1, ...) | No. Other screens and flash layouts |

The board number alone is not enough, check the stock firmware version. **A wrong or interrupted firmware update can
kill the badge for good** unless you can restore it over wires from a backup of that same badge. You do this at your
own risk, on hardware you own.

## Build

Linux x86-64 or WSL. You do not need to open the badge or have a dump of it. Needs about 5 GB of disk space and:

    sudo apt install git curl make gcc python3 xz-utils clang lld llvm libsm6 libice6

Then:

    ./build.sh

That takes a few minutes after the downloads and leaves these in `out/`:

| File | What |
|---|---|
| `bg05-doom.ufw` | The firmware: menu, engine, sound effects and music |
| `doom.dat` | The level, 758 KB. It goes to the badge separately |
| `app.bin` | The program inside the firmware, only for comparing |

The build is repeatable. These are the SHA-256 sums of the version that was played on the badge:

    38c94029cd7b6283736a53d2a3788876f32d5855051c7e26390989ffc467db77  app.bin
    ebca70ee52b8da13a4f687040ebaba7854aa5c84b917dbf951cecea56687caa7  doom.dat

`bg05-doom.ufw` itself has a different sum every time, because JieLi's packaging tool scrambles one 144-byte member
(`blimit.bin`) with a new key on each run. Tested on Ubuntu 24.04 (WSL) with clang 20.

The steps also work one at a time: `./build.sh fetch`, `data`, `firmware`. If you do have a dump of your badge's
stock flash, `STOCK=dump.bin ./build.sh firmware` also checks the image against it.

`./build.sh test` plays the game on the PC (it also needs `gcc-multilib`): scripted and random fingers, damaged game
data, memory checks. Screenshots and the recorded sound land in `out/test/`.

## Install

1. **The firmware.** The image is a native RCSP update, like the BG02 image of
   [ElectronicCats/jieli-ble-badge-research](https://github.com/ElectronicCats/jieli-ble-badge-research). Their
   project has the tools, the instructions and the warnings, so read them there:
   [BG02 hardware and recovery](https://github.com/ElectronicCats/jieli-ble-badge-research/blob/main/docs/bg02-hardware.md),
   [updating over Bluetooth](https://github.com/ElectronicCats/jieli-ble-badge-research/blob/main/docs/ota-howto.md),
   [backups](https://github.com/ElectronicCats/jieli-ble-badge-research/blob/main/docs/dump-firmware.md) and
   [issue #13](https://github.com/ElectronicCats/jieli-ble-badge-research/issues/13), where people report how it went.
2. **The level.** Install their `qix-ble` Python package, open Settings > Update on the badge, unplug the charger and run
   `python send_doom.py ADDRESS out/doom.dat`. It takes a bit over 3 minutes and checks every block. If the connection
   breaks, run it again and it carries on.

Then choose DOOM in the menu.

## Controls

| | |
|---|---|
| Drag | Walk and turn |
| Tap | Open doors, press switches |
| Tap at the bottom edge | Next weapon |
| Button 2 | Shoot |
| Button 1 | Menu. Swipe to move, tap to choose. Options has Sound and Music: off, low, high |
| Hold button 1 for 2 seconds | Leave. The badge restarts |

Plugging in the charger also leaves the game. There are no saved games, and settings last until you leave.

## How it fits

**Flash.** The app may be 983,040 bytes and is about 931,000. `firmware/trim_menu.py` and `trim_audio.py` make the
room: they remove the scanner, the mouse, the spoofer, the firmware's own sound players and its debug text.

| Area | Use |
|---|---|
| `0x000000`-`0x0F9000` | Firmware |
| `0x103000`-`0x1CB000` | Game data. Holds stock pictures that this firmware never reads; sending the level erases them |
| `0x1CB000`-`0x1DB000` | Settings store |
| `0x1DD000`-`0x1FB000` | The update loader needs this, so it stays free |

The badge accepts writes to the game data area only (`0xD0` erase, `0xD1` write), and only on Settings > Update. `0xD5`
returns the CRC32 of a piece of it.

**Memory.** DOOM takes over the menu's 44 KB memory pool and its drawing buffer and needs about 30 KB more. It never
gives them back, which is why leaving restarts the badge.

**Screen.** The engine draws 320×240. The view is shown at full size with 40 columns cut off on each side, the status
bar at half size below it, where the circle is still wide enough, and health and ammo again in readable letters.

**Sound.** The speaker hangs directly on the chip's class D output, so the SDK's normal audio DAC calls are enough. An
extra task mixes up to 8 effects (IMA ADPCM, 11025 Hz) and the music to 44100 Hz.

**Music.** `port/doom_music.c` plays the note list by the rules of DOOM 1.9's own driver and `port/doom_opl.c` imitates
the OPL2 chip at 22050 Hz. About 70 % of the tune's energy is below 60 Hz, which this speaker cannot play, so it is
filtered out.

## What is where

| Path | What |
|---|---|
| `build.sh` | Downloads, converts, builds |
| `firmware/` | Edits to the ElectronicCats firmware and the JieLi SDK: BG05 flash layout, menu, game data commands |
| `doom/` | Imports the engine and adapts it; packs the level, the sounds and the music |
| `port/` | The badge side: screen, touch, buttons, storage, sound, music |
| `host/` | The PC test |
| `send_doom.py` | Sends the level; `test_send_doom.py` tests it against a simulated badge |

Every edit must match its place exactly, or the script stops without writing anything.

## Porting

For the BG02 with V35922, the game data has to start at `0x104000` or later, because its settings area (VM) ends there
and not at `0x103000`. That means `DOOM_DATA_ADDR` in `port/doom_hw.h`, the write window in `firmware/apply_doom.py`,
`ADDR` in `send_doom.py`, and the original layout numbers instead of those in `firmware/port_bg05.py`. The level would
still fit. Nobody has tried it. If you do, work on a badge you can restore over wires, and please open an issue.

## Thanks

- [ElectronicCats](https://github.com/ElectronicCats/jieli-ble-badge-research) for the badge firmware, the tools and the
  research, and DonutCatDev for the BG02 support and the idea of packaging without a dump
- [DMC100-Doom](https://github.com/ArturBieniek4/DMC100-Doom) by Artur Bieniek, the engine that runs in this little
  memory, and [atc1441's version of it](https://github.com/atc1441/USB-Flash-Drive-DOOM-MOVESPEED-MSSU10)
- [Squashware](https://github.com/fragglet/squashware) by fragglet, the small level file
- [Chocolate Doom](https://github.com/chocolate-doom/chocolate-doom), whose music driver this one follows
- id Software for DOOM and for releasing its source

## Licence

GPL-2.0-or-later, like the engine; see [LICENSE](LICENSE). The parts in `firmware/` contain short pieces of the
MIT-licensed badge patch, Copyright (c) 2026 Electronic Cats.

The JieLi SDK has closed parts that do not go together with the GPL. **Build images for yourself, but do not share
them.** They would also contain game data. DOOM is a trademark of id Software; this is a fan project and has nothing
to do with them, JieLi or the badge's maker.
