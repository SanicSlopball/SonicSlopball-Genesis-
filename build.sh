#!/bin/sh
# Usage: ./build.sh          build with clownmdemu-core (expects ./clownmdemu-core)
#        ./build.sh stub     build the test-pattern version without the core
# Needs SDL2 dev package (Linux) or an MSYS2 MinGW64 shell with mingw-w64-x86_64-SDL2 (Windows).
set -e
OUT=spinball
case "$(uname -s)" in MINGW*|MSYS*) OUT=spinball.exe ;; esac
if [ "$1" = "stub" ]; then
  SRC="main.c core_stub.c widescreen_patch.c"
else
  if [ ! -f clownmdemu-core/unity.c ]; then
    echo "clownmdemu-core not found. Run:  git clone --recursive https://github.com/Clownacy/clownmdemu-core.git"
    exit 1
  fi
  ./apply_core_patch.sh
  gcc -O2 -std=gnu99 -c clownmdemu-core/unity.c -o clownmdemu_unity.o
  SRC="main.c core_clownmd.c widescreen_patch.c clownmdemu_unity.o"
fi
gcc -O2 -std=gnu99 -Wall -Wextra -o "$OUT" $SRC $(sdl2-config --cflags --libs) -lm
echo "Built $OUT  ->  ./$OUT path/to/spinball.bin [--wide N] [--lpf]  (or just put spinball.bin next to the exe)"
