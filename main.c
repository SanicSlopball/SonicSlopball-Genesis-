/* Platform wrapper: SDL2 window, 16:9 scaling, input, audio, 59.92 Hz pacing.
 * The ROM is loaded from disk at run time and is never embedded or redistributed.
 * Usage: spinball [path/to/rom] [--wide N] [--lpf]
 *   Esc / F1 (or the pad Back button) opens the menu; F5 / F7 quick save / load state, F6 slot, F8 record inputs (F8 again stops), F9 replay the recording, F10 vsync, F11 fullscreen.
 *   With no path, the ROM is looked for next to the executable (spinball.bin, or any .bin/.gen/.md/.smd
 *   file there that is Sonic Spinball).  N = extra 8px tile columns per side (default 5 = 16:9).
 *   --lpf emulates the console's ~2.8 kHz audio output filter (duller sound). */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include "core.h"
#include "widescreen_patch.h"
#ifdef _WIN32
#include <windows.h>
#endif

static uint8_t *load_rom(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0x200 || n > 4 * 1024 * 1024) { fclose(f); return NULL; }
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    *len = (size_t)n;
    return b;
}

static int is_spinball(const uint8_t *r, size_t n) {
    return n >= 0x200 && !memcmp(r + 0x100, "SEGA", 4) && !memcmp(r + 0x120, "Sonic Spinball", 14);
}

/* Look for the ROM beside the executable. */
static uint8_t *find_rom_next_to_exe(size_t *len, char *found, size_t found_sz) {
    char *base = SDL_GetBasePath();
    if (!base) return NULL;
    char path[1024];
    snprintf(path, sizeof path, "%sspinball.bin", base);
    uint8_t *r = load_rom(path, len);
    if (r && is_spinball(r, *len)) { snprintf(found, found_sz, "%s", path); SDL_free(base); return r; }
    free(r);
    DIR *d = opendir(base);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        const char *dot = strrchr(de->d_name, '.');
        if (!dot) continue;
        if (SDL_strcasecmp(dot, ".bin") && SDL_strcasecmp(dot, ".gen") && SDL_strcasecmp(dot, ".md") && SDL_strcasecmp(dot, ".smd")) continue;
        snprintf(path, sizeof path, "%s%s", base, de->d_name);
        r = load_rom(path, len);
        if (r && is_spinball(r, *len)) { snprintf(found, found_sz, "%s", path); closedir(d); SDL_free(base); return r; }
        free(r);
    }
    if (d) closedir(d);
    SDL_free(base);
    return NULL;
}

/* ---------------- controllers ----------------
 * Windows: native XInput (xinput1_4.dll, loaded at run time) for Xbox-style pads, hot-plug aware.
 * Everywhere (and for non-XInput pads on Windows): SDL's game-controller API.  Keyboard always works. */
static int back_down;   /* pad Back/Select held this poll (opens the menu) */
#ifdef _WIN32
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XPad;
typedef struct { DWORD dwPacketNumber; XPad Gamepad; } XState;
typedef DWORD (WINAPI *XGetStateFn)(DWORD, XState *);
static XGetStateFn xinput_get;
static void xinput_load(void) {
    const char *names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (int i = 0; i < 3 && !xinput_get; i++) {
        HMODULE m = LoadLibraryA(names[i]);
        if (m) xinput_get = (XGetStateFn)(void *)GetProcAddress(m, "XInputGetState");
    }
}
static uint16_t read_xinput(void) {
    static int cooldown[4];            /* empty slots are polled only once a second: XInput is slow on them */
    uint16_t p = 0;
    if (!xinput_get) return 0;
    for (int i = 0; i < 4; i++) {
        XState st;
        if (cooldown[i] > 0) { cooldown[i]--; continue; }
        if (xinput_get((DWORD)i, &st) != 0) { cooldown[i] = 60; continue; }
        const XPad *g = &st.Gamepad;
        const int dz = 7849;           /* XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE */
        if ((g->wButtons & 0x0001) || g->sThumbLY >  dz) p |= PAD_UP;
        if ((g->wButtons & 0x0002) || g->sThumbLY < -dz) p |= PAD_DOWN;
        if ((g->wButtons & 0x0004) || g->sThumbLX < -dz) p |= PAD_LEFT;
        if ((g->wButtons & 0x0008) || g->sThumbLX >  dz) p |= PAD_RIGHT;
        if (g->wButtons & 0x0010) p |= PAD_START;                       /* Start */
        if (g->wButtons & 0x0020) back_down = 1;                        /* Back opens the menu */
        if (g->wButtons & (0x4000 | 0x0100)) p |= PAD_A;                /* X, LB  -> A (left flipper) */
        if (g->wButtons & 0x1000) p |= PAD_B;                           /* A      -> B */
        if (g->wButtons & (0x2000 | 0x0200)) p |= PAD_C;                /* B, RB  -> C (right flipper) */
        if (g->bLeftTrigger > 100)  p |= PAD_A;
        if (g->bRightTrigger > 100) p |= PAD_C;
    }
    return p;
}
#endif

static SDL_GameController *pads[4];
static void pads_refresh(void) {
    for (int i = 0; i < 4; i++) {
        if (pads[i] && !SDL_GameControllerGetAttached(pads[i])) { SDL_GameControllerClose(pads[i]); pads[i] = NULL; }
    }
    for (int j = 0; j < SDL_NumJoysticks(); j++) {
        if (!SDL_IsGameController(j)) continue;
        SDL_GameController *c = SDL_GameControllerOpen(j);
        if (!c) continue;
        int dup = 0, slot = -1;
        for (int i = 0; i < 4; i++) { if (pads[i] == c) dup = 1; if (!pads[i] && slot < 0) slot = i; }
        if (dup || slot < 0) { SDL_GameControllerClose(c); continue; }   /* SDL returns the same handle if already open */
        pads[slot] = c;
    }
}
static uint16_t read_sdl_pads(void) {
    uint16_t p = 0;
    for (int i = 0; i < 4; i++) {
        SDL_GameController *c = pads[i];
        if (!c) continue;
#ifdef _WIN32
        /* Xbox-style pads are already handled by native XInput; avoid double input. */
        if (xinput_get && SDL_GameControllerGetType(c) == SDL_CONTROLLER_TYPE_XBOX360) continue;
        if (xinput_get && SDL_GameControllerGetType(c) == SDL_CONTROLLER_TYPE_XBOXONE) continue;
#endif
#define BTN(b) SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_##b)
#define AXIS(a) SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_##a)
        if (BTN(DPAD_UP)    || AXIS(LEFTY) < -7849) p |= PAD_UP;
        if (BTN(DPAD_DOWN)  || AXIS(LEFTY) >  7849) p |= PAD_DOWN;
        if (BTN(DPAD_LEFT)  || AXIS(LEFTX) < -7849) p |= PAD_LEFT;
        if (BTN(DPAD_RIGHT) || AXIS(LEFTX) >  7849) p |= PAD_RIGHT;
        if (BTN(START)) p |= PAD_START;
        if (BTN(BACK)) back_down = 1;
        if (BTN(X) || BTN(LEFTSHOULDER)  || AXIS(TRIGGERLEFT)  > 12000) p |= PAD_A;
        if (BTN(A)) p |= PAD_B;
        if (BTN(B) || BTN(RIGHTSHOULDER) || AXIS(TRIGGERRIGHT) > 12000) p |= PAD_C;
    }
    return p;
}

/* ---------------- tiny 5x7 font for the menu / messages ---------------- */
static const struct { char c; unsigned char r[7]; } FONT[] = {
 {' ',{0,0,0,0,0,0,0}},{'A',{14,17,17,31,17,17,17}},{'B',{30,17,17,30,17,17,30}},{'C',{14,17,16,16,16,17,14}},
 {'D',{30,17,17,17,17,17,30}},{'E',{31,16,16,30,16,16,31}},{'F',{31,16,16,30,16,16,16}},{'G',{14,17,16,23,17,17,15}},
 {'H',{17,17,17,31,17,17,17}},{'I',{14,4,4,4,4,4,14}},{'J',{7,2,2,2,2,18,12}},{'K',{17,18,20,24,20,18,17}},
 {'L',{16,16,16,16,16,16,31}},{'M',{17,27,21,21,17,17,17}},{'N',{17,25,21,19,17,17,17}},{'O',{14,17,17,17,17,17,14}},
 {'P',{30,17,17,30,16,16,16}},{'Q',{14,17,17,17,21,18,13}},{'R',{30,17,17,30,20,18,17}},{'S',{15,16,16,14,1,1,30}},
 {'T',{31,4,4,4,4,4,4}},{'U',{17,17,17,17,17,17,14}},{'V',{17,17,17,17,17,10,4}},{'W',{17,17,17,21,21,21,10}},
 {'X',{17,17,10,4,10,17,17}},{'Y',{17,17,10,4,4,4,4}},{'Z',{31,1,2,4,8,16,31}},
 {'0',{14,17,19,21,25,17,14}},{'1',{4,12,4,4,4,4,14}},{'2',{14,17,1,2,4,8,31}},{'3',{31,2,4,2,1,17,14}},
 {'4',{2,6,10,18,31,2,2}},{'5',{31,16,30,1,1,17,14}},{'6',{6,8,16,30,17,17,14}},{'7',{31,1,2,4,8,8,8}},
 {'8',{14,17,17,14,17,17,14}},{'9',{14,17,17,15,1,2,12}},
 {':',{0,4,0,0,0,4,0}},{'-',{0,0,0,31,0,0,0}},{'.',{0,0,0,0,0,12,12}},{'/',{1,1,2,4,8,16,16}},
 {'>',{8,4,2,1,2,4,8}},{'<',{2,4,8,16,8,4,2}},{'+',{0,4,4,31,4,4,0}},{'!',{4,4,4,4,4,0,4}},
 {'(',{2,4,8,8,8,4,2}},{')',{8,4,2,2,2,4,8}},
};
static void draw_text(SDL_Renderer *ren, int x, int y, const char *t, Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    for (; *t; ++t, x += 6) {
        char c = (*t >= 'a' && *t <= 'z') ? (char)(*t - 32) : *t;
        for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++) {
            if (FONT[i].c != c) continue;
            for (int row = 0; row < 7; row++)
                for (int col = 0; col < 5; col++)
                    if (FONT[i].r[row] & (16 >> col)) SDL_RenderDrawPoint(ren, x + col, y + row);
            break;
        }
    }
}

static void audio_cb(void *ud, Uint8 *stream, int bytes) {
    (void)ud;
    core_audio((int16_t *)stream, bytes / 4);
}

static uint16_t read_pad(void) {
    back_down = 0;
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    uint16_t p = 0;
    if (k[SDL_SCANCODE_UP])     p |= PAD_UP;
    if (k[SDL_SCANCODE_DOWN])   p |= PAD_DOWN;
    if (k[SDL_SCANCODE_LEFT])   p |= PAD_LEFT;
    if (k[SDL_SCANCODE_RIGHT])  p |= PAD_RIGHT;
    if (k[SDL_SCANCODE_Z])      p |= PAD_A;
    if (k[SDL_SCANCODE_X])      p |= PAD_B;
    if (k[SDL_SCANCODE_C])      p |= PAD_C;
    if (k[SDL_SCANCODE_RETURN]) p |= PAD_START;
#ifdef _WIN32
    p |= read_xinput();
#endif
    p |= read_sdl_pads();
    return p;
}

/* ---------------- settings and save states (files live next to the executable) ---------------- */
typedef struct { int vsync, fullscreen, smooth, integer, lowpass, slot, lives, level, fast; } Settings;
static Settings cfg = { 1, 0, 0, 0, 0, 1, 0, 0, 0 };
static char base_dir[1024] = "";

static void make_path(char *out, size_t n, const char *name) { snprintf(out, n, "%s%s", base_dir, name); }

static void settings_load(void) {
    char p[1100]; make_path(p, sizeof p, "spinball.ini");
    FILE *f = fopen(p, "r"); if (!f) return;
    char line[128]; int v;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "vsync=%d", &v) == 1) cfg.vsync = v != 0;
        else if (sscanf(line, "fullscreen=%d", &v) == 1) cfg.fullscreen = v != 0;
        else if (sscanf(line, "smooth=%d", &v) == 1) cfg.smooth = v != 0;
        else if (sscanf(line, "integer_scale=%d", &v) == 1) cfg.integer = v != 0;
        else if (sscanf(line, "console_audio_filter=%d", &v) == 1) cfg.lowpass = v != 0;
        else if (sscanf(line, "state_slot=%d", &v) == 1 && v >= 1 && v <= 9) cfg.slot = v;
        else if (sscanf(line, "unlimited_lives=%d", &v) == 1) cfg.lives = v != 0;
        else if (sscanf(line, "level=%d", &v) == 1 && v >= 0 && v <= 3) cfg.level = v;
        else if (sscanf(line, "fast_logic=%d", &v) == 1) cfg.fast = v != 0;
    }
    fclose(f);
}
static void settings_save(void) {
    char p[1100]; make_path(p, sizeof p, "spinball.ini");
    FILE *f = fopen(p, "w"); if (!f) return;
    fprintf(f, "vsync=%d\nfullscreen=%d\nsmooth=%d\ninteger_scale=%d\nconsole_audio_filter=%d\nstate_slot=%d\nunlimited_lives=%d\nlevel=%d\nfast_logic=%d\n",
            cfg.vsync, cfg.fullscreen, cfg.smooth, cfg.integer, cfg.lowpass, cfg.slot, cfg.lives, cfg.level, cfg.fast);
    fclose(f);
}

static uint32_t rom_hash;
static int wide_tiles;
typedef struct { char magic[4]; uint32_t version, size, rom_hash, wide; } StateHeader;

static int state_save_file(const char *name) {
    char p[1100]; make_path(p, sizeof p, name);
    size_t n = core_state_size(); void *buf = malloc(n); if (!buf) return 0;
    core_state_save(buf);
    StateHeader h = { {'S','P','B','S'}, 1, (uint32_t)n, rom_hash, (uint32_t)wide_tiles };
    FILE *f = fopen(p, "wb"); int ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(buf, 1, n, f) == n;
    if (f) fclose(f);
    free(buf); return ok;
}
/* returns 1 ok, 0 no file / unreadable, -1 incompatible (different ROM, size or widescreen setting) */
static int state_load_file(const char *name) {
    char p[1100]; make_path(p, sizeof p, name);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    StateHeader h; size_t n = core_state_size(); void *buf = malloc(n); int r = 0;
    if (buf && fread(&h, sizeof h, 1, f) == 1) {
        if (memcmp(h.magic, "SPBS", 4) || h.version != 1 || h.size != n || h.rom_hash != rom_hash || h.wide != (uint32_t)wide_tiles) r = -1;
        else if (fread(buf, 1, n, f) == n) { core_state_load(buf); r = 1; }
    }
    free(buf); fclose(f); return r;
}

static int state_save(int slot) { char name[32]; snprintf(name, sizeof name, "spinball_state%d.sav", slot); return state_save_file(name); }
static int state_load(int slot) { char name[32]; snprintf(name, sizeof name, "spinball_state%d.sav", slot); return state_load_file(name); }

/* ---------------- input recorder ----------------
 * F8 starts recording: it saves spinball_rec.sav and then logs the pad every emulated frame to spinball_rec.inp.
 * F8 again stops.  F9 loads spinball_rec.sav and replays spinball_rec.inp exactly (any key press cancels it).
 * Sending both files lets a bug be reproduced frame for frame on another machine. */
static FILE *rec_f; static long rec_n;
static uint8_t *play_buf; static long play_len, play_pos; static uint16_t play_held;   /* buttons held when replay began: ignored until released */
static void rec_stop(void) { if (rec_f) { fclose(rec_f); rec_f = NULL; } }
static int rec_start(void) {
    char p[1100]; rec_stop();
    if (!state_save_file("spinball_rec.sav")) return 0;
    make_path(p, sizeof p, "spinball_rec.inp");
    rec_f = fopen(p, "wb"); if (!rec_f) return 0;
    fwrite("SPBI", 1, 4, rec_f); rec_n = 0; return 1;
}
static int play_start(void) {
    char p[1100]; make_path(p, sizeof p, "spinball_rec.inp");
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 4 ? malloc((size_t)n) : NULL;
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n || memcmp(b, "SPBI", 4)) { free(b); fclose(f); return 0; }
    fclose(f);
    if (state_load_file("spinball_rec.sav") != 1) { free(b); return 0; }
    free(play_buf); play_buf = b; play_len = n; play_pos = 4; return 1;
}

/* ---------------- menu ---------------- */
enum { M_RESUME, M_LEVEL, M_STARTLEVEL, M_LIVES, M_VSYNC, M_FULLSCREEN, M_FILTER, M_SCALE, M_AUDIO, M_FAST, M_SLOT, M_SAVE, M_LOAD, M_RESET, M_QUIT, M_COUNT };

static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex;

static void apply_vsync(void) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
    SDL_RenderSetVSync(ren, cfg.vsync);
#else
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, cfg.vsync ? "1" : "0");
#endif
}
static void apply_filter(void) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, cfg.smooth ? "linear" : "nearest");
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, CORE_MAX_W, CORE_MAX_H);
}
static void apply_fullscreen(void) { SDL_SetWindowFullscreen(win, cfg.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }

static char toast[64]; static Uint32 toast_until;
static void show_toast(const char *m) { snprintf(toast, sizeof toast, "%s", m); toast_until = SDL_GetTicks() + 2000; }

int main(int argc, char **argv) {
    const char *rom_path = NULL;
    int wide = 5, cli_lpf = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wide") && i + 1 < argc) wide = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--lpf")) cli_lpf = 1;
        else rom_path = argv[i];
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    { char *b = SDL_GetBasePath(); if (b) { snprintf(base_dir, sizeof base_dir, "%s", b); SDL_free(b); } }
    settings_load();
    if (cli_lpf) cfg.lowpass = 1;
    size_t rom_len = 0;
    char rom_found[1024] = "";
    uint8_t *rom = rom_path ? load_rom(rom_path, &rom_len) : find_rom_next_to_exe(&rom_len, rom_found, sizeof rom_found);
    if (!rom) {
        const char *msg = "Sonic Spinball ROM not found.\nPut your own legally-obtained spinball.bin in the same folder as this program.";
        fprintf(stderr, "%s\n", msg);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sonic Spinball", msg, NULL);
        return 1;
    }
    if (!is_spinball(rom, rom_len)) {
        const char *msg = "That file is not Sonic Spinball (USA/Europe Genesis ROM).";
        fprintf(stderr, "%s\n", msg);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sonic Spinball", msg, NULL);
        return 1;
    }
    rom_hash = 2166136261u; for (size_t i = 0; i < rom_len && i < 0x100000; i++) rom_hash = (rom_hash ^ rom[i]) * 16777619u;
    wide_tiles = wide;
    core_lowpass = cfg.lowpass;
    if (core_init(rom, rom_len, wide) != 0) { fprintf(stderr, "Core failed to initialise.\n"); return 1; }
    core_cheat_unlimited_lives(cfg.lives);
    core_set_fast_logic(cfg.fast);
#ifdef _WIN32
    xinput_load();
#endif
    pads_refresh();
    win = SDL_CreateWindow("Sonic Spinball (widescreen)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           1200, 672, SDL_WINDOW_RESIZABLE);
    ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | (cfg.vsync ? SDL_RENDERER_PRESENTVSYNC : 0)) : NULL;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, 0);          /* fall back to whatever renderer exists (e.g. software) */
    if (!win || !ren) { fprintf(stderr, "SDL window/renderer: %s\n", SDL_GetError()); return 1; }
    apply_filter();
    SDL_RenderSetIntegerScale(ren, cfg.integer ? SDL_TRUE : SDL_FALSE);
    if (cfg.fullscreen) apply_fullscreen();
    int last_w = 0, last_h = 0;

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024; want.callback = audio_cb;
    SDL_AudioDeviceID adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (adev) SDL_PauseAudioDevice(adev, 0); else fprintf(stderr, "Audio disabled: %s\n", SDL_GetError());

    const double step = 1.0 / 59.9227;
    const double freq = (double)SDL_GetPerformanceFrequency();
    Uint64 prev = SDL_GetPerformanceCounter();
    double acc = 0;
    int running = 1, menu_open = 0, sel = 0, prev_back = 0, swallow = 0;
    uint16_t prev_pad = 0;

    while (running) {
        SDL_Event e;
        int nav_up = 0, nav_down = 0, nav_left = 0, nav_right = 0, nav_ok = 0, nav_back = 0, do_save = 0, do_load = 0, do_rec = 0, do_play = 0;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = 0;
            if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_CONTROLLERDEVICEREMOVED) pads_refresh();
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                switch (e.key.keysym.sym) {
                    case SDLK_ESCAPE: case SDLK_F1: nav_back = 1; break;
                    case SDLK_F11: cfg.fullscreen = !cfg.fullscreen; apply_fullscreen(); break;
                    case SDLK_F10: cfg.vsync = !cfg.vsync; apply_vsync(); show_toast(cfg.vsync ? "VSYNC ON" : "VSYNC OFF"); break;
                    case SDLK_F5: do_save = 1; break;
                    case SDLK_F7: do_load = 1; break;
                    case SDLK_F8: do_rec = 1; break;
                    case SDLK_F9: do_play = 1; break;
                    case SDLK_F6: cfg.slot = cfg.slot % 9 + 1; { char m[32]; snprintf(m, sizeof m, "STATE SLOT %d", cfg.slot); show_toast(m); } break;
                    default: break;
                }
                if (menu_open) switch (e.key.keysym.sym) {
                    case SDLK_UP: nav_up = 1; break;
                    case SDLK_DOWN: nav_down = 1; break;
                    case SDLK_LEFT: nav_left = 1; break;
                    case SDLK_RIGHT: nav_right = 1; break;
                    case SDLK_RETURN: case SDLK_z: case SDLK_SPACE: nav_ok = 1; break;
                    default: break;
                }
            }
        }
        uint16_t pad = read_pad();
        int back_edge = back_down && !prev_back; prev_back = back_down;
        if (back_edge) nav_back = 1;
        if (menu_open) {          /* pad navigation uses edges of the d-pad / A / B */
            uint16_t edge = pad & (uint16_t)~prev_pad;
            if (edge & PAD_UP) nav_up = 1;
            if (edge & PAD_DOWN) nav_down = 1;
            if (edge & PAD_LEFT) nav_left = 1;
            if (edge & PAD_RIGHT) nav_right = 1;
            if (edge & (PAD_B | PAD_START)) nav_ok = 1;   /* Xbox A / Start */
            if (edge & PAD_C) nav_back = 1;               /* Xbox B */
        }
        prev_pad = pad;
        if (swallow) { if (pad) pad = 0; else swallow = 0; }   /* ignore buttons still held from closing the menu */

        if (nav_back) { menu_open = !menu_open; if (!menu_open) swallow = 1; }
        if (menu_open) {
            int act = nav_ok, dir = nav_right - nav_left;
            if (nav_up) sel = (sel + M_COUNT - 1) % M_COUNT;
            if (nav_down) sel = (sel + 1) % M_COUNT;
            if (sel == M_LEVEL && dir) cfg.level = (cfg.level + dir + 4) % 4;
            if (sel == M_LEVEL && nav_ok) cfg.level = (cfg.level + 1) % 4;
            if (dir && (sel == M_LIVES || sel == M_VSYNC || sel == M_FULLSCREEN || sel == M_FILTER || sel == M_SCALE || sel == M_AUDIO || sel == M_FAST)) act = 1;
            if (sel == M_SLOT && dir) cfg.slot = (cfg.slot - 1 + dir + 9) % 9 + 1;
            if (sel == M_SLOT && nav_ok) cfg.slot = cfg.slot % 9 + 1;
            if (act) switch (sel) {
                case M_RESUME: menu_open = 0; swallow = 1; break;
                case M_STARTLEVEL: core_start_level(cfg.level); menu_open = 0; swallow = 1; { char m[48]; snprintf(m, sizeof m, "STARTING LEVEL %d", cfg.level + 1); show_toast(m); } break;
                case M_LIVES: cfg.lives = !cfg.lives; core_cheat_unlimited_lives(cfg.lives); break;
                case M_VSYNC: cfg.vsync = !cfg.vsync; apply_vsync(); break;
                case M_FULLSCREEN: cfg.fullscreen = !cfg.fullscreen; apply_fullscreen(); break;
                case M_FILTER: cfg.smooth = !cfg.smooth; apply_filter(); break;
                case M_SCALE: cfg.integer = !cfg.integer; SDL_RenderSetIntegerScale(ren, cfg.integer ? SDL_TRUE : SDL_FALSE); break;
                case M_AUDIO: cfg.lowpass = !cfg.lowpass; core_set_lowpass(cfg.lowpass); break;
                case M_FAST: cfg.fast = !cfg.fast; core_set_fast_logic(cfg.fast); show_toast(cfg.fast ? "FAST GAME LOGIC ON" : "ORIGINAL GAME SPEED"); break;
                case M_SAVE: do_save = 1; menu_open = 0; swallow = 1; break;
                case M_LOAD: do_load = 1; menu_open = 0; swallow = 1; break;
                case M_RESET: core_reset(); menu_open = 0; swallow = 1; show_toast("GAME RESET"); break;
                case M_QUIT: running = 0; break;
                default: break;
            }
        }
        if (do_save || do_load) {
            char m[48];
            if (adev) SDL_LockAudioDevice(adev);
            if (do_save) { snprintf(m, sizeof m, state_save(cfg.slot) ? "STATE SAVED - SLOT %d" : "SAVE FAILED - SLOT %d", cfg.slot); }
            else { int r = state_load(cfg.slot); snprintf(m, sizeof m, r == 1 ? "STATE LOADED - SLOT %d" : r < 0 ? "STATE INCOMPATIBLE - SLOT %d" : "NO STATE IN SLOT %d", cfg.slot); }
            if (adev) SDL_UnlockAudioDevice(adev);
            show_toast(m);
        }

        if (do_rec) {
            if (adev) SDL_LockAudioDevice(adev);
            if (rec_f) { char m[48]; long n = rec_n; rec_stop(); snprintf(m, sizeof m, "RECORDED %ld FRAMES", n); show_toast(m); }
            else show_toast(rec_start() ? "RECORDING (F8 = STOP)" : "RECORD FAILED");
            if (adev) SDL_UnlockAudioDevice(adev);
        }
        if (do_play) {
            if (adev) SDL_LockAudioDevice(adev);
            rec_stop();
            if (play_start()) { play_held = pad; show_toast("REPLAYING (PRESS A BUTTON TO STOP)"); } else show_toast("NO RECORDING / INCOMPATIBLE");
            if (adev) SDL_UnlockAudioDevice(adev);
        }

        Uint64 now = SDL_GetPerformanceCounter();
        acc += (double)(now - prev) / freq;
        prev = now;
        if (acc > 0.25) acc = 0.25;
        int ran = 0;
        if (menu_open) acc = 0;     /* game is paused while the menu is up */
        while (acc >= step) {
            if (adev) SDL_LockAudioDevice(adev);
            uint16_t use = pad;
            if (play_buf) {
                play_held &= pad;
                if (pad & ~play_held) { free(play_buf); play_buf = NULL; show_toast("REPLAY CANCELLED"); }
                else if (play_pos < play_len) use = play_buf[play_pos++];
                else { free(play_buf); play_buf = NULL; show_toast("REPLAY FINISHED"); }
            }
            if (rec_f) { fputc((int)(use & 0xFF), rec_f); rec_n++; }
            core_run_frame(use);
            if (adev) SDL_UnlockAudioDevice(adev);
            acc -= step; ran = 1;
        }
        int w = core_width(), h = core_height();
        if (w != last_w || h != last_h) {          /* picture size is decided by the core (widescreen tiles) */
            SDL_RenderSetLogicalSize(ren, w, h);
            char title[96];
            snprintf(title, sizeof title, "Sonic Spinball (widescreen) - %dx%d", w, h);
            SDL_SetWindowTitle(win, title);
            last_w = w; last_h = h;
        }
        if (ran || menu_open || cfg.vsync || SDL_GetTicks() < toast_until + 50) {
            SDL_UpdateTexture(tex, NULL, core_framebuffer(), CORE_MAX_W * 4);
            SDL_Rect src = { 0, 0, w, h };
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, &src, NULL);
            if (menu_open) {
                char line[M_COUNT][40];
                snprintf(line[M_RESUME], 40, "RESUME");
                { static const char *names[4] = { "TOXIC CAVES", "LAVA POWERHOUSE", "THE MACHINE", "SHOWDOWN" };
                  snprintf(line[M_LEVEL], 40, "LEVEL: < %s >", names[cfg.level]); }
                snprintf(line[M_STARTLEVEL], 40, "START SELECTED LEVEL");
                snprintf(line[M_LIVES], 40, "UNLIMITED LIVES: %s", cfg.lives ? "ON" : "OFF");
                snprintf(line[M_VSYNC], 40, "VSYNC: %s", cfg.vsync ? "ON" : "OFF");
                snprintf(line[M_FULLSCREEN], 40, "FULLSCREEN: %s", cfg.fullscreen ? "ON" : "OFF");
                snprintf(line[M_FILTER], 40, "FILTER: %s", cfg.smooth ? "SMOOTH" : "SHARP");
                snprintf(line[M_SCALE], 40, "SCALING: %s", cfg.integer ? "INTEGER" : "FIT");
                snprintf(line[M_AUDIO], 40, "CONSOLE AUDIO FILTER: %s", cfg.lowpass ? "ON" : "OFF");
                snprintf(line[M_FAST], 40, "FASTER GAME LOGIC: %s", cfg.fast ? "ON" : "OFF");
                snprintf(line[M_SLOT], 40, "STATE SLOT: < %d >", cfg.slot);
                snprintf(line[M_SAVE], 40, "SAVE STATE");
                snprintf(line[M_LOAD], 40, "LOAD STATE");
                snprintf(line[M_RESET], 40, "RESET GAME");
                snprintf(line[M_QUIT], 40, "QUIT");
                int bw = 200, bh = M_COUNT * 11 + 26, bx = (w - bw) / 2, by = (h - bh) / 2;
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 0, 0, 24, 215);
                SDL_Rect r = { bx, by, bw, bh }; SDL_RenderFillRect(ren, &r);
                SDL_SetRenderDrawColor(ren, 255, 255, 255, 255); SDL_RenderDrawRect(ren, &r);
                draw_text(ren, bx + 8, by + 6, "SONIC SPINBALL", 255, 220, 40);
                for (int i = 0; i < M_COUNT; i++) {
                    if (i == sel) draw_text(ren, bx + 8, by + 22 + i * 11, ">", 255, 255, 255);
                    if (i == sel) draw_text(ren, bx + 16, by + 22 + i * 11, line[i], 255, 255, 255);
                    else draw_text(ren, bx + 16, by + 22 + i * 11, line[i], 150, 170, 230);
                }
            }
            if (SDL_GetTicks() < toast_until) {
                int tw = (int)strlen(toast) * 6 + 8;
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 200);
                SDL_Rect r = { w - tw - 4, h - 14, tw, 11 }; SDL_RenderFillRect(ren, &r);
                draw_text(ren, w - tw, h - 12, toast, 255, 255, 255);
            }
            SDL_RenderPresent(ren);
        }
        if (!cfg.vsync && !ran) SDL_Delay(1);
    }
    settings_save();
    core_shutdown();
    if (adev) SDL_CloseAudioDevice(adev);
    SDL_DestroyTexture(tex); SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    free(rom);
    return 0;
}
