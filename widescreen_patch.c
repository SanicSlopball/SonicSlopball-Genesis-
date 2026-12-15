/* Load-time widescreen patch for Sonic Spinball (Genesis, USA, GM MK-1537-00).
 *
 * The game only keeps ~41 columns of each scrolling plane valid in VRAM, because that is all a 320px
 * screen can show.  With the picture widened, the extra margin would show stale tiles.  This patch makes
 * the game's own streaming code keep `margin` extra columns valid on both sides:
 *   - row writer ($D8D0E): width 41 -> 41+2*margin, and callers start `margin` columns further left
 *   - column writer ($D8E12): callers write the column `margin` to the left and `margin` to the right
 *   - level-start fill ($FF446): fills columns -margin .. 39+margin
 * New code lives in the cartridge's unused 0xFF padding at the end of the ROM. */
#include "widescreen_patch.h"
#include <string.h>

#define ROW_WRITER   0x0D8D0Eu
#define COL_WRITER   0x0D8E12u
#define STUB_BASE    0x0FFD00u
#define GRID_BASE    0x0FFE60u   /* object-grid stubs (free padding after the level-select stub) */
#define GRID_FLAG    0x00FFFD10u /* RAM word: 0 = normal pass, 1 = middle-cell pass (unused by the game) */

static int expect(const uint8_t *r, uint32_t a, const char *hex)
{
    while (*hex) {
        unsigned v; int i;
        for (i = 0, v = 0; i < 2; ++i) { char c = hex[i]; v = v * 16 + (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10); }
        if (r[a++] != v) return 0;
        hex += 2;
    }
    return 1;
}
static void w16(uint8_t *r, uint32_t a, unsigned v) { r[a] = (uint8_t)(v >> 8); r[a + 1] = (uint8_t)v; }
static void w32(uint8_t *r, uint32_t a, uint32_t v) { w16(r, a, v >> 16); w16(r, a + 2, v & 0xFFFF); }

int spinball_widescreen_patch(uint8_t *rom, size_t len, int margin)
{
    uint32_t col_stub, row_stub, p;
    int i;
    static const uint32_t col_calls[] = { 0x0D500A, 0x0D5056 };
    static const uint32_t row_calls[] = { 0x0D50DA, 0x0D512C, 0x0D5180, 0x0D51AA };
    if (len < 0x100000 || margin < 1 || margin > 11) return 1;
    if (memcmp(rom + 0x120, "Sonic Spinball", 14) != 0 || memcmp(rom + 0x180, "GM MK-1537 -00", 14) != 0) return 2;
    /* Make sure every byte we touch is exactly what we expect (and the padding is really unused). */
    for (i = 0; i < 2; ++i) if (!expect(rom, col_calls[i], "4eb9000d8e12")) return 3;
    for (i = 0; i < 4; ++i) if (!expect(rom, row_calls[i], "4eb9000d8d0e")) return 3;
    if (!expect(rom, 0x0D8DA2, "7a28") || !expect(rom, 0x0FF462, "4242") || !expect(rom, 0x0FF47C, "0c420028")
        || !expect(rom, 0x0FF470, "4eb9000d8e12")) return 3;
    if (!expect(rom, 0x0D6606, "30290036e248321092400c4101406c1ed240d2406d18302800026d12906900380c4000df6c080069000200224e750269fffd00224e75")
        || !expect(rom, 0x0D668A, "30290036e24892400c4101406c0ed240d2406d080069000200224e750269fffd")
        || !expect(rom, 0x0D6220, "383900ff57546a024244") || !expect(rom, 0x0D61F8, "0646013f") || !expect(rom, 0x0D6230, "0645013f")
        || !expect(rom, 0x0E2094, "0640ffd8") || !expect(rom, 0x0E20A2, "0640015c")
        || !expect(rom, 0x0EDE34, "0640ffe4") || !expect(rom, 0x0EDE42, "0640015c")
        || !expect(rom, 0x0D7FF6, "0c6e013ffff6") || !expect(rom, 0x0D8000, "302efff648c0")
        || !expect(rom, 0x0D5786, "0640ffce") || !expect(rom, 0x0D5796, "06400172")
        || !expect(rom, 0x0D4FEA, "5344360460085244260406430028") || !expect(rom, 0x0D61EA, "4e56ffec48e73f3c") || !expect(rom, 0x0D622A, "3a3900ff5754") || !expect(rom, 0x0D61F2, "3c39")) return 3;
    for (p = STUB_BASE; p < STUB_BASE + 0x140; ++p) if (rom[p] != 0xFF) return 4;
    for (p = GRID_BASE; p < 0x100000u; ++p) if (rom[p] != 0xFF) return 4;

    /* ---- stubs ---- */
    col_stub = p = STUB_BASE;
    /* The scroll updater asks for one new column per tile of horizontal movement (it steps column by column
     * until it reaches the camera's tile): on a left step the column is d4 itself (the new left edge), on a
     * right step it is d4+40 (the new right edge).  Draw just that column, `margin` tiles further out, with a
     * single call (this routine must stay as cheap as the original).  The direction is taken from the
     * updater's own d4 register, not from the camera position, which has already moved by then. */
    w16(rom, p, 0x302F); w16(rom, p + 2, 6); p += 4;                                               /* move.w 6(a7),d0        column */
    w16(rom, p, 0xB044); p += 2;                                                                   /* cmp.w d4,d0            */
    w16(rom, p, 0x670C); p += 2;                                                                   /* beq.s left             */
    w16(rom, p, 0x066F); w16(rom, p + 2, (unsigned)margin); w16(rom, p + 4, 6); p += 6;            /* right: addi.w #N,6(a7) */
    w16(rom, p, 0x4EF9); w32(rom, p + 2, COL_WRITER); p += 6;                                      /*        jmp column writer */
    w16(rom, p, 0x046F); w16(rom, p + 2, (unsigned)margin); w16(rom, p + 4, 6); p += 6;            /* left:  subi.w #N,6(a7) */
    w16(rom, p, 0x4EF9); w32(rom, p + 2, COL_WRITER); p += 6;                                      /*        jmp column writer */
    p = (p + 1) & ~1u; p = (p + 7) & ~7u;
    row_stub = p;
    /* The row writer cannot cope with a negative start column (its block index maths is unsigned and
     * would read garbage for the whole row), so clamp the start at 0.  41+2N tiles from column 0 still
     * cover everything that can be visible when the camera is within N tiles of the left edge. */
    w16(rom, p, 0x302F); w16(rom, p + 2, 6); p += 4;                                               /* move.w 6(a7),d0  */
    w16(rom, p, 0x0440); w16(rom, p + 2, (unsigned)margin); p += 4;                                /* subi.w #N,d0     */
    w16(rom, p, 0x6C02); p += 2;                                                                   /* bge.s +2         */
    w16(rom, p, 0x7000); p += 2;                                                                   /* moveq #0,d0      */
    w16(rom, p, 0x3F40); w16(rom, p + 2, 6); p += 4;                                               /* move.w d0,6(a7)  */
    w16(rom, p, 0x4EF9); w32(rom, p + 2, ROW_WRITER); p += 6;                                      /* jmp row writer   */

    /* ---- object visibility / activation ----
     * The game decides which objects are "on screen" (and so get sprites, and when level objects such as
     * bumpers get spawned) using a 320px-wide window around the camera.  Widen all of those windows by the
     * margin in pixels so objects appear before they scroll into the wider picture, not inside it. */
    {
        const unsigned px = (unsigned)margin * 8u;
        uint32_t s1, s2, s3, s4;
        /* on-screen flag, variant 1 (object with move/animation prologue) */
        p = (p + 7) & ~7u; s1 = p;
        w16(rom, p +  0, 0x3029); w16(rom, p +  2, 0x0036);                    /* move.w 54(a1),d0 */
        w16(rom, p +  4, 0xE248);                                              /* lsr.w #1,d0 */
        w16(rom, p +  6, 0x3210);                                              /* move.w (a0),d1 */
        w16(rom, p +  8, 0x9240);                                              /* sub.w d0,d1 */
        w16(rom, p + 10, 0x0C41); w16(rom, p + 12, 0x140 + px);                /* cmpi.w #320+px,d1 */
        w16(rom, p + 14, 0x6C22);                                              /* bge off */
        w16(rom, p + 16, 0xD240); w16(rom, p + 18, 0xD240);                    /* add.w d0,d1 x2 */
        w16(rom, p + 20, 0x0641); w16(rom, p + 22, px);                        /* addi.w #px,d1 */
        w16(rom, p + 24, 0x6D18);                                              /* blt off */
        w16(rom, p + 26, 0x3028); w16(rom, p + 28, 0x0002);                    /* move.w 2(a0),d0 */
        w16(rom, p + 30, 0x6D12);                                              /* blt off */
        w16(rom, p + 32, 0x9069); w16(rom, p + 34, 0x0038);                    /* sub.w 56(a1),d0 */
        w16(rom, p + 36, 0x0C40); w16(rom, p + 38, 0x00DF);                    /* cmpi.w #223,d0 */
        w16(rom, p + 40, 0x6C08);                                              /* bge off */
        w16(rom, p + 42, 0x0069); w16(rom, p + 44, 0x0002); w16(rom, p + 46, 0x0022); /* ori.w #2,34(a1) */
        w16(rom, p + 48, 0x4E75);                                              /* rts */
        w16(rom, p + 50, 0x0269); w16(rom, p + 52, 0xFFFD); w16(rom, p + 54, 0x0022); /* off: andi.w #$fffd,34(a1) */
        w16(rom, p + 56, 0x4E75);                                              /* rts */
        p += 58; p = (p + 7) & ~7u; s2 = p;
        /* on-screen flag, variant 2 (X already relative to screen in d1) */
        w16(rom, p +  0, 0x3029); w16(rom, p +  2, 0x0036);
        w16(rom, p +  4, 0xE248);
        w16(rom, p +  6, 0x9240);
        w16(rom, p +  8, 0x0C41); w16(rom, p + 10, 0x140 + px);
        w16(rom, p + 12, 0x6C12);                                              /* bge off */
        w16(rom, p + 14, 0xD240); w16(rom, p + 16, 0xD240);
        w16(rom, p + 18, 0x0641); w16(rom, p + 20, px);
        w16(rom, p + 22, 0x6D08);                                              /* blt off */
        w16(rom, p + 24, 0x0069); w16(rom, p + 26, 0x0002); w16(rom, p + 28, 0x0022);
        w16(rom, p + 30, 0x4E75);
        w16(rom, p + 32, 0x0269); w16(rom, p + 34, 0xFFFD); w16(rom, p + 36, 0x0022);
        w16(rom, p + 38, 0x4E75);
        p += 40; p = (p + 7) & ~7u; s3 = p;
        /* spawn-grid left edge: camera X minus margin */
        w16(rom, p + 0, 0x3839); w32(rom, p + 2, 0x00FF5754);                  /* move.w ($ff5754).l,d4 */
        w16(rom, p + 6, 0x0444); w16(rom, p + 8, px);                          /* subi.w #px,d4 */
        w16(rom, p + 10, 0x4E75);
        p += 12; p = (p + 7) & ~7u; s4 = p;
        /* sprite-piece culling: the sprite builder drops pieces right of x=319 or entirely left of x=0 */
        w16(rom, p + 0, 0x302E); w16(rom, p + 2, 0xFFF6);                      /* move.w -10(a6),d0 */
        w16(rom, p + 4, 0x48C0);                                               /* ext.l d0 */
        w16(rom, p + 6, 0x0680); w32(rom, p + 8, px);                          /* addi.l #px,d0 */
        w16(rom, p + 12, 0x4EF9); w32(rom, p + 14, 0x0D8006);                  /* jmp back */
        if (p + 20 > STUB_BASE + 0x140) return 5;

        w16(rom, 0x0D6606, 0x4EF9); w32(rom, 0x0D6606 + 2, s1);
        w16(rom, 0x0D668A, 0x4EF9); w32(rom, 0x0D668A + 2, s2);
        (void)s3;
        /* Object update grid.  The game only updates/draws objects that live in the (up to four) corner cells of the
         * camera box, in a grid of 360x264 pixel cells.  A box wider than 360 px can span THREE cells horizontally and
         * would skip the middle one (its objects would freeze and their sprites stay behind), so the routine is run a
         * second time for the centre point of the box whenever the box covers three columns. */
        {
            uint32_t q = GRID_BASE, o_orig, s3n, s5n, wrap;
            const unsigned lim = 0x13Fu + px;
            o_orig = q;                                                            /* original routine entry, relocated */
            w16(rom, q, 0x4E56); w16(rom, q + 2, 0xFFEC);                          /* link a6,#-20 */
            w16(rom, q + 4, 0x48E7); w16(rom, q + 6, 0x3F3C);                      /* movem.l d2-d7/a2-a5,-(a7) */
            w16(rom, q + 8, 0x4EF9); w32(rom, q + 10, 0x0D61F2);                   /* jmp $D61F2 */
            q += 14; q = (q + 1) & ~1u; s3n = q;                                   /* left edge (d4) */
            w16(rom, q, 0x3839); w32(rom, q + 2, 0x00FF5754);                      /* move.w ($ff5754).l,d4 */
            w16(rom, q + 6, 0x4A79); w32(rom, q + 8, GRID_FLAG);                   /* tst.w flag */
            w16(rom, q + 12, 0x6606);                                              /* bne.s centre */
            w16(rom, q + 14, 0x0444); w16(rom, q + 16, px);                        /* subi.w #px,d4 */
            w16(rom, q + 18, 0x4E75);                                              /* rts */
            w16(rom, q + 20, 0x0644); w16(rom, q + 22, 160);                       /* centre: addi.w #160,d4 */
            w16(rom, q + 24, 0x4E75);                                              /* rts */
            q += 26; s5n = q;                                                      /* right edge (d5), the routine then adds 0x13F+px */
            w16(rom, q, 0x3A39); w32(rom, q + 2, 0x00FF5754);                      /* move.w ($ff5754).l,d5 */
            w16(rom, q + 6, 0x4A79); w32(rom, q + 8, GRID_FLAG);                   /* tst.w flag */
            w16(rom, q + 12, 0x6704);                                              /* beq.s normal */
            w16(rom, q + 14, 0x0445); w16(rom, q + 16, lim - 160u);                /* subi.w #lim-160,d5 */
            w16(rom, q + 18, 0x4E75);                                              /* normal: rts */
            q += 20; wrap = q;                                                     /* entry replacing $D61EA */
            w16(rom, q, 0x4279); w32(rom, q + 2, GRID_FLAG);                       /* clr.w flag */
            w16(rom, q + 6, 0x4EB9); w32(rom, q + 8, o_orig);                      /* jsr original (normal box) */
            w16(rom, q + 12, 0x3039); w32(rom, q + 14, 0x00FF5754);                /* move.w camX,d0 */
            w16(rom, q + 18, 0x0440); w16(rom, q + 20, px);                        /* subi.w #px,d0 */
            w16(rom, q + 22, 0x6C02); w16(rom, q + 24, 0x7000);                    /* bge.s +2 ; moveq #0,d0 */
            w16(rom, q + 26, 0x48C0);                                              /* ext.l d0 */
            w16(rom, q + 28, 0x223C); w32(rom, q + 30, 0x168);                     /* move.l #$168,d1 */
            w16(rom, q + 34, 0x4EB9); w32(rom, q + 36, 0x0FF8E6);                  /* jsr ($ff8e6).l  (d0 = d0 / d1) */
            w16(rom, q + 40, 0x2F00);                                              /* move.l d0,-(a7)   left cell */
            w16(rom, q + 42, 0x3039); w32(rom, q + 44, 0x00FF5754);                /* move.w camX,d0 */
            w16(rom, q + 48, 0x0640); w16(rom, q + 50, lim);                       /* addi.w #lim,d0 */
            w16(rom, q + 52, 0x3239); w32(rom, q + 54, 0x00FF5748);                /* move.w ($ff5748).l,d1 */
            w16(rom, q + 58, 0x0641); w16(rom, q + 60, lim);                       /* addi.w #lim,d1   (level limit) */
            w16(rom, q + 62, 0xB041);                                              /* cmp.w d1,d0 */
            w16(rom, q + 64, 0x6F02); w16(rom, q + 66, 0x3001);                    /* ble.s +2 ; move.w d1,d0 */
            w16(rom, q + 68, 0x48C0);                                              /* ext.l d0 */
            w16(rom, q + 70, 0x223C); w32(rom, q + 72, 0x168);                     /* move.l #$168,d1 */
            w16(rom, q + 76, 0x4EB9); w32(rom, q + 78, 0x0FF8E6);                  /* jsr ($ff8e6).l   right cell */
            w16(rom, q + 82, 0x909F);                                              /* sub.l (a7)+,d0   columns - 1 */
            w16(rom, q + 84, 0x0C80); w32(rom, q + 86, 2);                         /* cmpi.l #2,d0 */
            w16(rom, q + 90, 0x6D0E);                                              /* blt.s done */
            w16(rom, q + 92, 0x33FC); w16(rom, q + 94, 1); w32(rom, q + 96, GRID_FLAG);   /* move.w #1,flag */
            w16(rom, q + 100, 0x4EB9); w32(rom, q + 102, o_orig);                  /* jsr original (centre cell) */
            w16(rom, q + 106, 0x4279); w32(rom, q + 108, GRID_FLAG);               /* done: clr.w flag */
            w16(rom, q + 112, 0x4E75);                                             /* rts */
            q += 114;
            if (q > 0x100000u) return 5;
            w16(rom, 0x0D6220, 0x4EB9); w32(rom, 0x0D6220 + 2, s3n);               /* left edge:  jsr s3n (6 bytes, same size) */
            w16(rom, 0x0D622A, 0x4EB9); w32(rom, 0x0D622A + 2, s5n);               /* right edge: jsr s5n */
            w16(rom, 0x0D61EA, 0x4EF9); w32(rom, 0x0D61EA + 2, wrap);              /* entry -> wrapper */
        }
        w16(rom, 0x0D7FF6 + 2, 0x13F + px);                                    /* sprite-piece right cull */
        w16(rom, 0x0D8000, 0x4EF9); w32(rom, 0x0D8000 + 2, s4);                /* left cull */
        w16(rom, 0x0D61F8 + 2, 0x13F + px);                                    /* spawn grid: right edge / level limit */
        w16(rom, 0x0D6230 + 2, 0x13F + px);
        /* the two other object-activation windows: camX-40 .. camX+348 and camX-28 .. camX+348 */
        w16(rom, 0x0E2094 + 2, (0x10000u - 40u - px) & 0xFFFF); w16(rom, 0x0E20A2 + 2, 0x15C + px);
        /* per-frame static-object window (camX-50 .. camX+370): grow it when the picture is wider than that */
        w16(rom, 0x0D5786 + 2, (0x10000u - 2u - px) & 0xFFFF); w16(rom, 0x0D5796 + 2, 0x142 + px);
        w16(rom, 0x0EDE34 + 2, (0x10000u - 28u - px) & 0xFFFF); w16(rom, 0x0EDE42 + 2, 0x15C + px);
    }

    /* ---- hook the callers ---- */
    for (i = 0; i < 2; ++i) w32(rom, col_calls[i] + 2, col_stub);
    for (i = 0; i < 4; ++i) w32(rom, row_calls[i] + 2, row_stub);

    /* ---- row writer: 41 -> 41+2N tiles ---- */
    rom[0x0D8DA2 + 1] = (uint8_t)(40 + 2 * margin);

    /* ---- level-start fill: columns -N .. 39+N ---- */
    w16(rom, 0x0FF462, 0x7400 | (unsigned)((-margin) & 0xFF));                                     /* moveq #-N,d2 */
    w16(rom, 0x0FF47C + 2, (unsigned)(0x28 + margin));                                             /* cmpi.w #40+N,d2 */
    return 0;
}

/* ---- level select ----
 * Game-start code at $D43A6 does "clr.w d3; tst.b ($FFF8F8).l; beq ..." where d3 is the starting level (0..3).
 * We redirect it to a stub that loads d3 from a host-controlled MOVEQ, so the level can be chosen from the menu
 * (the game's own button-code level select is disabled on this ROM revision). */
#define LEVEL_STUB 0x0FFE40u
int spinball_level_select_install(uint8_t *rom, size_t len)
{
    uint32_t p = LEVEL_STUB;
    if (len < 0x100000 || !expect(rom, 0x0D43A6, "42434a3900fff8f8")) return 3;
    for (; p < LEVEL_STUB + 0x10; ++p) if (rom[p] != 0xFF) return 4;
    p = LEVEL_STUB;
    w16(rom, p, 0x7600);                                       /* moveq #0,d3   (immediate patched by _set) */
    w16(rom, p + 2, 0x4A39); w32(rom, p + 4, 0x00FFF8F8);      /* tst.b ($fff8f8).l */
    w16(rom, p + 8, 0x4EF9); w32(rom, p + 10, 0x000D43AE);     /* jmp $D43AE (the beq) */
    w16(rom, 0x0D43A6, 0x4EF9); w32(rom, 0x0D43A6 + 2, LEVEL_STUB);
    return 0;
}
void spinball_level_select_set(uint8_t *rom, int level)
{
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    w16(rom, LEVEL_STUB, 0x7600u | (unsigned)level);
}
/* ---- unlimited lives: the two "subq.b #1,70(a2)" (lose a ball) become "tst.b 70(a2)" so flags stay sane ---- */
void spinball_unlimited_lives(uint8_t *rom, int on)
{
    static const uint32_t sites[] = { 0x0D4D2C, 0x0DC250 };
    for (int i = 0; i < 2; ++i) w32(rom, sites[i], on ? 0x4A2A0046u : 0x532A0046u);
}
