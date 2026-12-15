/* Headless runner for development: runs the ROM through core_clownmd.c without SDL.
 * usage: headless rom.bin frames out_prefix wide_tiles "script" "shots"
 *   script: comma list of  from-to=BUTTONS   (BUTTONS joined by + : UP DOWN LEFT RIGHT A B C START)
 *   shots : comma list of frame numbers to save as PPM
 * Also writes out_prefix.wav (44.1 kHz stereo) with all audio produced. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"

static uint16_t parse_buttons(const char *s)
{
    uint16_t p = 0;
    if (strstr(s, "UP")) p |= PAD_UP;
    if (strstr(s, "DOWN")) p |= PAD_DOWN;
    if (strstr(s, "LEFT")) p |= PAD_LEFT;
    if (strstr(s, "RIGHT")) p |= PAD_RIGHT;
    if (strstr(s, "START")) p |= PAD_START;
    {   const char *q = s; while ((q = strchr(q, 'A'))) { if (!(q > s && q[-1] >= 'A' && q[-1] <= 'Z') && !(q[1] >= 'A' && q[1] <= 'Z')) p |= PAD_A; ++q; } }
    {   const char *q = s; while ((q = strchr(q, 'B'))) { if (!(q > s && q[-1] >= 'A' && q[-1] <= 'Z') && !(q[1] >= 'A' && q[1] <= 'Z')) p |= PAD_B; ++q; } }
    {   const char *q = s; while ((q = strchr(q, 'C'))) { if (!(q > s && q[-1] >= 'A' && q[-1] <= 'Z') && !(q[1] >= 'A' && q[1] <= 'Z')) p |= PAD_C; ++q; } }
    return p;
}

static void write_wav(const char *path, const int16_t *d, size_t frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t data = (uint32_t)(frames * 4), riff = 36 + data, sr = 44100, br = 44100 * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
    if (!f) return;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(d, 4, frames, f); fclose(f);
}

int main(int argc, char **argv)
{
    FILE *f;
    long n;
    uint8_t *rom;
    int frames, wide, i;
    const char *prefix = argc > 3 ? argv[3] : "out";
    char buf[512];
    struct { int a, b; uint16_t pad; } script[256]; int ns = 0;
    int shots[256]; int nshots = 0;
    int16_t *audio; size_t afr = 0; double need = 0;

    if (argc < 4) { fprintf(stderr, "usage: headless rom frames prefix [wide] [script] [shots]\n"); return 1; }
    f = fopen(argv[1], "rb"); if (!f) { perror("rom"); return 1; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    rom = malloc((size_t)n); if (fread(rom, 1, (size_t)n, f) != (size_t)n) return 1; fclose(f);
    frames = atoi(argv[2]);
    wide = argc > 4 ? atoi(argv[4]) : 5;
    if (argc > 5) {
        char *s = strdup(argv[5]), *tok = strtok(s, ",");
        while (tok && ns < 256) {
            int a, b; char btn[64];
            if (sscanf(tok, "%d-%d=%63s", &a, &b, btn) == 3) { script[ns].a = a; script[ns].b = b; script[ns].pad = parse_buttons(btn); ns++; }
            tok = strtok(NULL, ",");
        }
    }
    if (argc > 6) {
        char *s = strdup(argv[6]), *tok = strtok(s, ",");
        while (tok && nshots < 256) { shots[nshots++] = atoi(tok); tok = strtok(NULL, ","); }
    }
    if (core_init(rom, (size_t)n, wide) != 0) { fprintf(stderr, "core_init failed\n"); return 1; }
    audio = malloc((size_t)(frames + 2) * 760 * 4);
    for (i = 0; i < frames; ++i) {
        uint16_t pad = 0; int k, nf;
        for (k = 0; k < ns; ++k) if (i >= script[k].a && i <= script[k].b) pad |= script[k].pad;
        core_run_frame(pad);
        need += 44100.0 / 59.9227; nf = (int)need; need -= nf;
        core_audio(audio + afr * 2, nf); afr += (size_t)nf;
        for (k = 0; k < nshots; ++k) if (shots[k] == i) {
            int x, y, w = core_width(), h = core_height();
            const uint32_t *fb = core_framebuffer();
            snprintf(buf, sizeof buf, "%s_%05d.ppm", prefix, i);
            f = fopen(buf, "wb"); fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (y = 0; y < h; ++y) for (x = 0; x < w; ++x) { uint32_t p = fb[y * CORE_MAX_W + x]; fputc((p >> 16) & 255, f); fputc((p >> 8) & 255, f); fputc(p & 255, f); }
            fclose(f);
        }
    }
    snprintf(buf, sizeof buf, "%s.wav", prefix); write_wav(buf, audio, afr);
    fprintf(stderr, "ran %d frames, %zu audio frames, picture %dx%d\n", frames, afr, core_width(), core_height());
    core_shutdown();
    return 0;
}
