#!/bin/sh
# Adds a runtime-adjustable 68k execution divider to clownmdemu-core (AGPLv3, same licence).
# Audio/FM/PSG timing keep using the real divider, so only CPU speed changes.
# Idempotent.  Run from the project directory.
set -e
H=clownmdemu-core/source/clownmdemu.h
B=clownmdemu-core/source/bus-main-m68k.c
grep -q CLOWNMDEMU_M68K_EXEC_DIVIDER "$H" && exit 0
sed -i '/#define CLOWNMDEMU_M68K_CLOCK_DIVIDER 7/a extern int clownmd_exec_divider;\n#define CLOWNMDEMU_M68K_EXEC_DIVIDER (clownmd_exec_divider)' "$H"
sed -i '/Clown68000_DoCycles(&clownmdemu->m68k/s/CLOWNMDEMU_M68K_CLOCK_DIVIDER/CLOWNMDEMU_M68K_EXEC_DIVIDER/g' "$B"
sed -i '/MakeCycleMegaDrive(callback_user_data->sync.m68k.current_cycle + current_cycle \* CLOWNMDEMU_M68K_CLOCK_DIVIDER)/s/CLOWNMDEMU_M68K_CLOCK_DIVIDER/CLOWNMDEMU_M68K_EXEC_DIVIDER/' "$B"
