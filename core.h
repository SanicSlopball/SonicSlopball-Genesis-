/* Interface between the platform wrapper (main.c) and the game core. */
#ifndef CORE_API_H
#define CORE_API_H
#include <stdint.h>
#include <stddef.h>

#define CORE_MAX_W 1024   /* framebuffer row stride; actual size comes from core_width()/core_height() */
#define CORE_MAX_H 512

/* Genesis pad bits */
enum { PAD_UP = 1, PAD_DOWN = 2, PAD_LEFT = 4, PAD_RIGHT = 8,
       PAD_B = 16, PAD_C = 32, PAD_A = 64, PAD_START = 128 };

extern int core_lowpass;   /* 1 = emulate console output low-pass filter (set before core_init) */
int  core_init(const uint8_t *rom, size_t len, int widescreen_tiles);  /* 0 on success */
void core_run_frame(uint16_t pad);                  /* advance one video frame */
const uint32_t *core_framebuffer(void);             /* ARGB8888, rows are CORE_MAX_W pixels apart */
int  core_width(void);                              /* current picture size */
int  core_height(void);
void core_audio(int16_t *out, int frames);          /* interleaved stereo, 44100 Hz */
void core_shutdown(void);
size_t core_state_size(void);                       /* save states (in memory; main.c writes them to files) */
void core_state_save(void *dst);
void core_state_load(const void *src);
void core_reset(void);
void core_set_lowpass(int on);
void core_set_fast_logic(int on);                   /* 0 = original game speed (default), 1 = faster 68k */
void core_cheat_unlimited_lives(int on);
void core_start_level(int level);                   /* 0..3; resets the game and starts that level */
#endif
