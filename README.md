[README.md](https://github.com/user-attachments/files/36357368/README.md)
# Sonic Spinball — Widescreen PC Port

A native Windows/Linux port of **Sonic Spinball** (Sega Genesis, 1993) that plays in true **16:9 widescreen**. It doesn't stretch the picture or crop it. The game's own code is patched so it draws real level and objects into the extra space on both sides.

The original game runs on an embedded [clownmdemu-core](https://github.com/Clownacy/clownmdemu-core) Mega Drive core, wrapped in a small SDL2 frontend. The game's code gets widescreen patches when it loads. **No ROM is included.** You need your own copy of the game.

---

## Features

### True widescreen
- **400×224 by default (16:9)**, adjustable with `--wide N` (extra 8-pixel tile columns per side).
- **Background tiles are drawn into the margins.** The game normally keeps only ~41 tile columns valid in VRAM, which is all a 320-pixel screen needs. The patch widens the game's own row writer, column writer and level-start fill so the extra columns always hold the right graphics. Nothing stale shows at the edges.
- **Objects stay alive off the original screen edge.** The spawn grid, the object update grid, the activation windows and the static-object window are all widened. Bumpers, enemies and moving parts spawn, animate and run in the new space, not just inside the middle 320 pixels.
- **No sprite cut-off.** The sprite builder's left and right culling limits are moved out to the new screen width.
- **HUD bar extended** across the full width, so the top bar doesn't end in garbage tiles.
- **Clean level edges.** Anything past the real ends of a level map is blacked out, so you never see the junk the game would stream from beyond the map.
- **Safety-checked patching.** Before changing anything, the patcher checks every byte it touches against the expected USA ROM (GM MK-1537-00). If the ROM doesn't match, it changes nothing and falls back to plain widescreen. The ROM file on disk is never modified.

### Gameplay extras (in-game menu)
- **Level select:** start directly at Toxic Caves, Lava Powerhouse, The Machine or Showdown.
- **Unlimited lives** toggle.
- **Faster game logic** (optional): runs the 68000 about 2.3× faster to remove the game's well-known slowdown. Audio timing is unaffected. Off by default, so the game plays at original speed.

### PC features
- **Save states:** 9 slots, quick save/load on F5/F7. Each state records which ROM and widescreen setting it was made with, so an incompatible state is refused instead of crashing.
- **Input recording and replay** (F8/F9): records the exact pad input frame by frame from a save state. Handy for reproducing bugs on another machine.
- **Controller support:** native XInput for Xbox pads (hot-plug), plus SDL game-controller support for PlayStation, Switch and other pads. Keyboard always works. Triggers and shoulder buttons work as flippers.
- **Display options:** fullscreen (borderless desktop), vsync, sharp or smooth filtering, fit or integer scaling, and a resizable window.
- **Accurate timing:** paced to the Genesis's real 59.92 Hz NTSC refresh rate.
- **Audio:** FM and PSG resampled to 44.1 kHz stereo, with an optional emulation of the console's ~2.8 kHz output low-pass filter for the original muffled sound.
- **Settings saved** to `spinball.ini` next to the program.
- **Finds the ROM automatically:** drop the ROM next to the exe under any name (`.bin`/`.gen`/`.md`/`.smd`).

---

## Getting started (Windows)

1. Download the latest release zip and extract it.
2. Put your **Sonic Spinball (USA) Genesis ROM** in the same folder.
3. Run `spinball.exe`.

## Controls

| Action | Keyboard | Xbox-style pad |
|---|---|---|
| D-pad | Arrow keys | D-pad / left stick |
| A (left flipper) | Z | X, LB, LT |
| B | X | A |
| C (right flipper) | C | B, RB, RT |
| Start | Enter | Start |
| Menu (pauses) | Esc / F1 | Back / View |
| Quick save / load | F5 / F7 | — |
| Next state slot | F6 | — |
| Record / replay input | F8 / F9 | — |
| Vsync / Fullscreen | F10 / F11 | — |

## Command line

```
spinball [path/to/rom] [--wide N] [--lpf]
```
- `--wide N` sets the extra tile columns per side (1–10, default 5 = 16:9).
- `--lpf` turns on the console audio low-pass filter.

---

## Building from source

Clone the emulator core next to the sources first:
```sh
git clone --recursive https://github.com/Clownacy/clownmdemu-core.git
```

**Linux** (needs the SDL2 development package):
```sh
./build.sh
```

**Windows (MSYS2 MinGW64 shell)** with `mingw-w64-x86_64-SDL2` installed:
```sh
./build.sh
```

**Cross-compiling for Windows from Linux** (mingw-w64 plus the SDL2 `-mingw` dev package):
```sh
./apply_core_patch.sh
x86_64-w64-mingw32-gcc -O2 -std=gnu99 -c clownmdemu-core/unity.c -o unity.o
x86_64-w64-mingw32-gcc -O2 -std=gnu99 -I$SDL/include/SDL2 -Dmain=SDL_main \
  -o spinball.exe main.c core_clownmd.c widescreen_patch.c unity.o \
  -L$SDL/lib -lmingw32 -lSDL2main -lSDL2 -mwindows -static-libgcc -lm
```
Ship `SDL2.dll` next to the exe.

`apply_core_patch.sh` adds a runtime-adjustable 68000 speed divider to the core, which the "faster game logic" option uses. It is safe to run more than once.

---

## Supported ROM

- **Sonic Spinball (USA)**, product code GM MK-1537-00.

Other revisions still boot, but they get plain widescreen without the tile and object patches, so the margins may show artifacts.

## Licence

This project links **clownmdemu-core**, which is licensed under the **GNU AGPLv3**, so the combined program is distributed under the AGPLv3 too. SDL2 is under the zlib licence.

Sonic Spinball and Sonic the Hedgehog are trademarks of SEGA. This project is not affiliated with or endorsed by SEGA, and it contains no game data.
