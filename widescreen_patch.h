#ifndef WIDESCREEN_PATCH_H
#define WIDESCREEN_PATCH_H
#include <stdint.h>
#include <stddef.h>
/* Applies the in-memory widescreen tile-streaming patch to a Sonic Spinball (USA) ROM image.
 * The ROM file on disk is never modified.  `margin` = extra 8px tile columns kept valid on each
 * side of the 40-column screen (1..11).  Returns 0 on success, nonzero if the ROM is not the
 * expected build (nothing is modified in that case). */
int spinball_widescreen_patch(uint8_t *rom, size_t len, int margin);

/* Extras (all in-memory, on the loaded ROM copy; return 0 on success):
 *  spinball_level_select_install: lets the host choose the starting level (0..3) via spinball_level_select_set.
 *  spinball_unlimited_lives:      on=1 stops the game from ever taking a life. */
int spinball_level_select_install(uint8_t *rom, size_t len);
void spinball_level_select_set(uint8_t *rom, int level);
void spinball_unlimited_lives(uint8_t *rom, int on);
#endif
