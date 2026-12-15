/* Game core built on clownmdemu-core (AGPLv3). This file is therefore also AGPLv3
 * when combined with it. Expects the core cloned next to this file as ./clownmdemu-core */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "widescreen_patch.h"
#include "clownmdemu-core/source/clownmdemu.h"

/* If the picture is shifted sideways by the widescreen margin, set this to 1
 * (it means the core's pixel pointer starts at left_boundary instead of at x = 0). */
#define PIXELS_RELATIVE_TO_LEFT 0

#define OUT_RATE 44100

static ClownMDEmu emu;                       /* large: keep it static, not on the stack */
static ClownMDEmu_Callbacks callbacks;
static ClownMDEmu_InitialConfiguration config;
static cc_u16l *rom_words;
static uint8_t *rom_bytes; static size_t rom_size;   /* patched ROM image (bytes), mirrored into rom_words */
static int autostart;                                /* >0: press Start automatically until the game is running */

/* ---- video ---- */
static uint32_t fb[CORE_MAX_W * CORE_MAX_H];
static uint32_t pal[256];
static int cur_w = 320, cur_h = 224;
int clownmd_exec_divider = 7;   /* 68k speed: 7 = real hardware, 3 = 2.3x (see apply_core_patch.sh) */
static int is_spinball;

static void colour_updated(void *ud, cc_u16f index, cc_u16f colour)
{
    unsigned r = colour & 15, g = (colour >> 4) & 15, b = (colour >> 8) & 15;
    (void)ud;
    if (index < 256)
        pal[index] = 0xff000000u | ((r * 17u) << 16) | ((g * 17u) << 8) | (b * 17u);
}

static void scanline_rendered(void *ud, cc_u16f scanline, const cc_u8l *pixels,
                              cc_u16f left, cc_u16f right, cc_u16f width, cc_u16f height)
{
    uint32_t *row;
    cc_u16f x;
    (void)ud;
#ifdef PROBE_PC
    probe_pc((int)scanline, (unsigned)emu.m68k.program_counter);
#endif
    if (width > CORE_MAX_W || height > CORE_MAX_H || scanline >= height || right > width) return;
    cur_w = (int)width; cur_h = (int)height;
    row = fb + (size_t)scanline * CORE_MAX_W;
    for (x = 0; x < width; ++x) {
        if (x >= left && x < right)
#if PIXELS_RELATIVE_TO_LEFT
            row[x] = pal[pixels[x - left]];
#else
            row[x] = pal[pixels[x]];
#endif
        else
            row[x] = 0xff000000u;
    }
    /* HUD bar: the game's HUD is the VDP "window" layer covering the top rows, but it only ever fills
       the original 40 columns, so the widescreen margins would show leftover tile data.  Extend the bar
       into the margins using the row's dominant (background) colour. */
    {
        const VDP_State *v = &emu.vdp.state;
        int margin = ((int)width - 320) / 2;
        if (margin > 0 && v->window.vertical_boundary > 0 && v->window.vertical_boundary <= 64 &&
            (scanline < v->window.vertical_boundary) != (v->window.aligned_bottom != 0) && !v->window.horizontal_boundary) {
            unsigned count[256]; unsigned best = 0, bestn = 0; uint32_t fill;
            memset(count, 0, sizeof count);
            for (x = (cc_u16f)margin; x < (cc_u16f)(margin + 320); ++x) { unsigned c = ++count[pixels[x]]; if (c > bestn) { bestn = c; best = pixels[x]; } }
            fill = pal[best];
            for (x = 0; x < (cc_u16f)margin; ++x) row[x] = fill;
            for (x = (cc_u16f)(margin + 320); x < width; ++x) row[x] = fill;
        }
        /* Level edges: the wider picture can reach past the ends of the level map, where the game never
           draws anything meaningful (the tile streamer reads whatever follows the map in ROM).  Black out
           everything left of world X 0 and right of the level's width while a level is being played. */
        if (margin > 0 && is_spinball && v->window.vertical_boundary > 0 && v->window.vertical_boundary <= 64 &&
            !((scanline < v->window.vertical_boundary) != (v->window.aligned_bottom != 0))) {
            static const int level_tiles[4] = { 0x28, 0x30, 0x2E, 0x38 };
            unsigned lvl = emu.state.m68k.ram[(0xFF75B0u & 0xFFFFu) >> 1];
            if (lvl < 4) {
                int lw = level_tiles[lvl] * 32;
                unsigned ha = ((unsigned)v->vram[v->hscroll_address & 0xFFFF] << 8) | v->vram[(v->hscroll_address + 1) & 0xFFFF];
                int cam_a = (int)((0x400u - (ha & 0x3FFu)) & 0x3FFu);
                int rx = (int)emu.state.m68k.ram[(0xFF5754u & 0xFFFFu) >> 1];
                int wrap = (rx - cam_a + 512) >> 10;
                int ax = cam_a + 1024 * wrap;           /* camera X in level pixels */
                for (x = 0; x < width; ++x) {
                    int wx = ax + (int)x - margin;
                    if (wx < 0 || wx >= lw) row[x] = 0xff000000u;
                }
            }
        }
    }
}

/* ---- input ---- */
static uint16_t pad_state;

static cc_bool input_requested(void *ud, cc_u8f player, ClownMDEmu_Button button)
{
    (void)ud;
    if (player != 0) return cc_false;
    switch (button) {
        case CLOWNMDEMU_BUTTON_UP:    return (pad_state & PAD_UP) != 0;
        case CLOWNMDEMU_BUTTON_DOWN:  return (pad_state & PAD_DOWN) != 0;
        case CLOWNMDEMU_BUTTON_LEFT:  return (pad_state & PAD_LEFT) != 0;
        case CLOWNMDEMU_BUTTON_RIGHT: return (pad_state & PAD_RIGHT) != 0;
        case CLOWNMDEMU_BUTTON_A:     return (pad_state & PAD_A) != 0;
        case CLOWNMDEMU_BUTTON_B:     return (pad_state & PAD_B) != 0;
        case CLOWNMDEMU_BUTTON_C:     return (pad_state & PAD_C) != 0;
        case CLOWNMDEMU_BUTTON_START: return (pad_state & PAD_START) != 0;
        default:                      return cc_false;
    }
}

/* ---- audio: FM (stereo) and PSG (mono) arrive at their native rates; resample + mix to 44.1 kHz ---- */
typedef struct { double fill, accL, accR, step; } Resamp;
static Resamp fm_rs, psg_rs;

#define QCAP 16384
static float fm_q[QCAP][2]; static size_t fm_n;
static float psg_q[QCAP];   static size_t psg_n;

#define RCAP 16384
static int16_t ring[RCAP][2]; static size_t r_head, r_count;

static void fm_emit(double l, double r)  { if (fm_n < QCAP) { fm_q[fm_n][0] = (float)l; fm_q[fm_n][1] = (float)r; ++fm_n; } }
static void psg_emit(double l, double r) { (void)r; if (psg_n < QCAP) psg_q[psg_n++] = (float)l; }

/* Box-filter resampler: each input sample contributes step = out_rate/in_rate of an output sample. */
static void rs_feed(Resamp *rs, double l, double r, void (*emit)(double, double))
{
    double left = rs->step;
    while (left > 0.0) {
        double need = 1.0 - rs->fill;
        if (left < need) { rs->accL += l * left; rs->accR += r * left; rs->fill += left; left = 0.0; }
        else {
            rs->accL += l * need; rs->accR += r * need;
            emit(rs->accL, rs->accR);
            rs->accL = rs->accR = 0.0; rs->fill = 0.0; left -= need;
        }
    }
}

static void fm_audio(void *ud, ClownMDEmu *e, size_t total,
                     void (*generate)(ClownMDEmu *, cc_s16l *, size_t))
{
    static cc_s16l tmp[4096 * CLOWNMDEMU_FM_CHANNEL_COUNT];
    (void)ud;
    while (total) {
        size_t n = total > 4096 ? 4096 : total, i;
        /* The core ADDS into this buffer (fm.c uses +=), so it must start zeroed every call. */
        memset(tmp, 0, n * CLOWNMDEMU_FM_CHANNEL_COUNT * sizeof tmp[0]);
        generate(e, tmp, n);
        for (i = 0; i < n; ++i)
            rs_feed(&fm_rs, (double)tmp[i * 2] / CLOWNMDEMU_FM_VOLUME_DIVISOR,
                            (double)tmp[i * 2 + 1] / CLOWNMDEMU_FM_VOLUME_DIVISOR, fm_emit);
        total -= n;
    }
}

static void psg_audio(void *ud, ClownMDEmu *e, size_t total,
                      void (*generate)(ClownMDEmu *, cc_s16l *, size_t))
{
    static cc_s16l tmp[4096 * CLOWNMDEMU_PSG_CHANNEL_COUNT];
    (void)ud;
    while (total) {
        size_t n = total > 4096 ? 4096 : total, i;
        /* PSG_Update also uses +=, so clear first. */
        memset(tmp, 0, n * CLOWNMDEMU_PSG_CHANNEL_COUNT * sizeof tmp[0]);
        generate(e, tmp, n);
        for (i = 0; i < n; ++i) {
            double s = (double)tmp[i] / CLOWNMDEMU_PSG_VOLUME_DIVISOR;
            rs_feed(&psg_rs, s, s, psg_emit);
        }
        total -= n;
    }
}

static void ring_push(int16_t l, int16_t r)
{
    if (r_count == RCAP) { r_head = (r_head + 1) % RCAP; --r_count; }   /* drop oldest on overflow */
    ring[(r_head + r_count) % RCAP][0] = l;
    ring[(r_head + r_count) % RCAP][1] = r;
    ++r_count;
}

static int16_t clamp16(double v) { return v > 32767.0 ? 32767 : v < -32768.0 ? -32768 : (int16_t)v; }

static void mix_pending(void)
{
    size_t n = fm_n < psg_n ? fm_n : psg_n, i;
    for (i = 0; i < n; ++i)
        ring_push(clamp16(fm_q[i][0] + psg_q[i]), clamp16(fm_q[i][1] + psg_q[i]));
    memmove(fm_q, fm_q + n, (fm_n - n) * sizeof fm_q[0]);   fm_n -= n;
    memmove(psg_q, psg_q + n, (psg_n - n) * sizeof psg_q[0]); psg_n -= n;
}

extern int core_lowpass;
static void rom_resync(void) { size_t i; for (i = 0; i < rom_size / 2; ++i) rom_words[i] = (cc_u16l)(((unsigned)rom_bytes[i * 2] << 8) | rom_bytes[i * 2 + 1]); }
void core_cheat_unlimited_lives(int on) { if (rom_bytes) { spinball_unlimited_lives(rom_bytes, on); rom_resync(); } }
/* Restart the game and start straight in level 0..3 (Toxic Caves, Lava Powerhouse, The Machine, Showdown). */
void core_start_level(int level)
{
    if (!rom_bytes) return;
    spinball_level_select_set(rom_bytes, level); rom_resync();
    core_reset();
    autostart = 4000;
}
/* ---- save states / runtime options ---- */
size_t core_state_size(void) { return sizeof(ClownMDEmu_StateBackup); }
void core_state_save(void *dst) { ClownMDEmu_SaveState(&emu, (ClownMDEmu_StateBackup *)dst); }
void core_state_load(const void *src)
{
    ClownMDEmu_LoadState(&emu, (const ClownMDEmu_StateBackup *)src);
    { int i; for (i = 0; i < 64; ++i) colour_updated(NULL, (cc_u16f)i, (cc_u16f)emu.vdp.state.cram[i]); }   /* rebuild our palette copy from CRAM */
    fm_n = psg_n = r_head = r_count = 0;                      /* drop queued audio from before the jump */
    memset(&fm_rs.fill, 0, sizeof(double)); fm_rs.accL = fm_rs.accR = 0; psg_rs.fill = psg_rs.accL = psg_rs.accR = 0;
}
void core_reset(void)
{
    ClownMDEmu_HardReset(&emu, cc_true, cc_false);
    fm_n = psg_n = r_head = r_count = 0;
}
void core_set_fast_logic(int on) { clownmd_exec_divider = on ? 3 : 7; }   /* 3 = 68k runs ~2.3x faster: less slowdown, but the game logic itself runs faster */
void core_set_lowpass(int on) { core_lowpass = on; emu.configuration.low_pass_filter_disabled = on ? cc_false : cc_true; }

int core_lowpass = 0;   /* set before core_init: 1 = emulate the console's ~2.8 kHz output filter (duller, "VA4" sound) */

void core_audio(int16_t *out, int frames)
{
    /* One-pole DC blocker (~7 Hz) removes the YM2612 ladder-DAC offset so there are no thumps at start/stop. */
    static double xl, yl, xr, yr;
    int i;
    for (i = 0; i < frames; ++i) {
        double l = 0, r = 0;
        if (r_count) { l = ring[r_head][0]; r = ring[r_head][1]; r_head = (r_head + 1) % RCAP; --r_count; }
        yl = l - xl + 0.999 * yl; xl = l;
        yr = r - xr + 0.999 * yr; xr = r;
        out[i * 2]     = (int16_t)(yl > 32767 ? 32767 : yl < -32768 ? -32768 : yl);
        out[i * 2 + 1] = (int16_t)(yr > 32767 ? 32767 : yr < -32768 ? -32768 : yr);
    }
}

/* ---- callbacks the game doesn't need (no Mega CD, no battery saves) ---- */
static void pcm_audio(void *ud, ClownMDEmu *e, size_t t, void (*g)(ClownMDEmu *, cc_s16l *, size_t)) { (void)ud; (void)e; (void)t; (void)g; }
static void cdda_audio(void *ud, ClownMDEmu *e, size_t t, void (*g)(ClownMDEmu *, cc_s16l *, size_t)) { (void)ud; (void)e; (void)t; (void)g; }
static void cd_seeked(void *ud, cc_u32f s) { (void)ud; (void)s; }
static void cd_sector_read(void *ud, cc_u16l *b) { (void)ud; (void)b; }
static cc_bool cd_track_seeked(void *ud, cc_u16f t, ClownMDEmu_CDDAMode m) { (void)ud; (void)t; (void)m; return cc_false; }
static size_t cd_audio_read(void *ud, cc_s16l *b, size_t f) { (void)ud; (void)b; (void)f; return 0; }
static cc_bool save_open_r(void *ud, const char *n) { (void)ud; (void)n; return cc_false; }
static cc_s16f save_read(void *ud) { (void)ud; return -1; }
static cc_bool save_open_w(void *ud, const char *n) { (void)ud; (void)n; return cc_false; }
static void save_written(void *ud, cc_u8f b) { (void)ud; (void)b; }
static void save_closed(void *ud) { (void)ud; }
static cc_bool save_removed(void *ud, const char *n) { (void)ud; (void)n; return cc_false; }
static cc_bool save_size(void *ud, const char *n, size_t *s) { (void)ud; (void)n; (void)s; return cc_false; }

static void log_cb(void *ud, const char *fmt, va_list args)
{
    (void)ud;
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
}

int core_init(const uint8_t *rom, size_t len, int widescreen_tiles)
{
    size_t words = len / 2, i;
    rom_words = (cc_u16l *)malloc(words * sizeof *rom_words);
    if (!rom_words) return -1;
    /* The core reads the cartridge as 16-bit words exactly as the 68000 sees them (big-endian). */
    {   /* Work on a private copy so the caller's buffer (and the file on disk) stay untouched. */
        rom_bytes = (uint8_t *)malloc(len); rom_size = len;
        if (!rom_bytes) return -1;
        memcpy(rom_bytes, rom, len);
        is_spinball = len >= 0x190 && memcmp(rom_bytes + 0x120, "Sonic Spinball", 14) == 0;
        if (widescreen_tiles > 0 && !getenv("WS_NOPATCH")) {
            int margin = widescreen_tiles + (getenv("WS_M0") ? 0 : 1); if (margin > 11) margin = 11;
            int rc = spinball_widescreen_patch(rom_bytes, len, margin);
            if (rc) fprintf(stderr, "widescreen patch not applied (code %d): unrecognised ROM, using plain widescreen\n", rc);
        }
        spinball_level_select_install(rom_bytes, len);          /* harmless no-op on other ROMs */
        for (i = 0; i < words; ++i)
            rom_words[i] = (cc_u16l)(((unsigned)rom_bytes[i * 2] << 8) | rom_bytes[i * 2 + 1]);
    }

    memset(&config, 0, sizeof config);
    config.general.region = CLOWNMDEMU_REGION_OVERSEAS;       /* USA ROM */
    config.general.tv_standard = CLOWNMDEMU_TV_STANDARD_NTSC;
    config.general.low_pass_filter_disabled = core_lowpass ? cc_false : cc_true;
    config.general.cd_add_on_enabled = cc_false;
    { const char *oc = getenv("SPINBALL_OC"); int d = oc ? atoi(oc) : 7; clownmd_exec_divider = (d >= 2 && d <= 7) ? d : 7; }  /* default = original console speed; the F1 menu option calls core_set_fast_logic() */
    config.vdp.widescreen_tiles = (widescreen_tiles < 0 ? 0 : widescreen_tiles);

    memset(&callbacks, 0, sizeof callbacks);
    callbacks.user_data = NULL;
    callbacks.colour_updated = colour_updated;
    callbacks.scanline_rendered = scanline_rendered;
    callbacks.input_requested = input_requested;
    callbacks.fm_audio_to_be_generated = fm_audio;
    callbacks.psg_audio_to_be_generated = psg_audio;
    callbacks.pcm_audio_to_be_generated = pcm_audio;
    callbacks.cdda_audio_to_be_generated = cdda_audio;
    callbacks.cd_seeked = cd_seeked;
    callbacks.cd_sector_read = cd_sector_read;
    callbacks.cd_track_seeked = cd_track_seeked;
    callbacks.cd_audio_read = cd_audio_read;
    callbacks.save_file_opened_for_reading = save_open_r;
    callbacks.save_file_read = save_read;
    callbacks.save_file_opened_for_writing = save_open_w;
    callbacks.save_file_written = save_written;
    callbacks.save_file_closed = save_closed;
    callbacks.save_file_removed = save_removed;
    callbacks.save_file_size_obtained = save_size;
    callbacks.sound_chip_written = NULL;                       /* documented as optional */

    fm_rs.step  = (double)OUT_RATE / (double)CLOWNMDEMU_FM_SAMPLE_RATE_NTSC;
    psg_rs.step = (double)OUT_RATE / (double)CLOWNMDEMU_PSG_SAMPLE_RATE_NTSC;

    ClownMDEmu_SetLogCallback(log_cb, NULL);
    ClownMDEmu_Constant_Initialise();
    ClownMDEmu_Initialise(&emu, &config, &callbacks);
    ClownMDEmu_SetCartridge(&emu, rom_words, (cc_u32f)words);
    ClownMDEmu_HardReset(&emu, cc_true, cc_false);
    return 0;
}

void core_run_frame(uint16_t pad)
{
    if (autostart > 0) {                         /* tap Start through the title/intro screens until gameplay (HUD window) appears */
        if (emu.vdp.state.window.vertical_boundary > 0 && autostart < 3900) autostart = 0;
        else { if ((autostart % 24) < 4) pad |= PAD_START; --autostart; }
    }
    pad_state = pad;
    ClownMDEmu_Iterate(&emu);
    mix_pending();
}

const uint32_t *core_framebuffer(void) { return fb; }
int core_width(void)  { return cur_w; }
int core_height(void) { return cur_h; }
void core_shutdown(void) { free(rom_words); rom_words = NULL; }
