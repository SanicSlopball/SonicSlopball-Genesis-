/* Placeholder core (test pattern) so the wrapper can be built without clownmdemu-core. */
#include <string.h>
#include "core.h"
#define SW 398
#define SH 224
static uint32_t fb[CORE_MAX_W * CORE_MAX_H];
static unsigned frame;
int core_init(const uint8_t *rom, size_t len, int wide) { (void)rom; (void)len; (void)wide; frame = 0; return 0; }
void core_run_frame(uint16_t pad) {
    const int margin = (SW - 320) / 2;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint32_t c = 0xff101828u + ((((x >> 3) + (y >> 3)) & 1) ? 0x00080808u : 0);
            if (x < margin || x >= SW - margin) c += 0x00200000u;
            if (x == margin || x == SW - margin - 1) c = 0xffffffffu;
            fb[y * CORE_MAX_W + x] = c;
        }
    int bx = (int)((frame * 2) % SW);
    for (int y = 100; y < 110; y++) for (int x = bx; x < bx + 6 && x < SW; x++) fb[y * CORE_MAX_W + x] = 0xff40c0ffu;
    for (int b = 0; b < 8; b++)
        for (int y = 4; y < 12; y++) for (int x = 4 + b * 12; x < 12 + b * 12; x++)
            fb[y * CORE_MAX_W + x] = (pad >> b) & 1 ? 0xff40ff40u : 0xff404040u;
    frame++;
}
const uint32_t *core_framebuffer(void) { return fb; }
int core_width(void) { return SW; }
int core_height(void) { return SH; }
void core_audio(int16_t *out, int frames) { memset(out, 0, (size_t)frames * 4); }
void core_shutdown(void) {}
void core_set_fast_logic(int on) { (void)on; }
