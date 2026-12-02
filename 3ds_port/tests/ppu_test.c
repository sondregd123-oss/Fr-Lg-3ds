/*
 * Checks src/3ds_ppu.c pixel by pixel on random screens against a referee: a
 * slow, literal reading of the GBA's rules that works out one pixel at a time
 * and shares no code with it. Runs on the PC: `make verify`.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "3ds_ppu.h"

static uint8_t sVram[0x18000] __attribute__((aligned(4)));
static uint16_t sPalette[512], sOam[512], sIo[512];

/* ── The referee ──────────────────────────────────────────────────────────── */

static int Signed16(unsigned v)
{
    return (int16_t)v;
}

static int Reference(int index)
{
    return (int32_t)((sIo[index] | (uint32_t)sIo[index + 1] << 16) << 4) >> 4;
}

/* A background's palette entry at a screen pixel, or 0 for transparent. */
static int RefBg(int bg, int x, int y)
{
    unsigned cnt = sIo[4 + bg], mode = sIo[0] & 7, entry, a, b;
    uint32_t chars = (cnt >> 2 & 3) * 0x4000, map = (cnt >> 8 & 31) * 0x800, at;
    int line = y, width, height, u, v, block;

    if (cnt & 0x40)
    {
        x -= x % ((sIo[0x26] & 15) + 1);
        y -= y % ((sIo[0x26] >> 4 & 15) + 1);
    }
    if ((mode == 1 && bg == 2) || (mode == 2 && bg >= 2))
    {
        const uint16_t *p = sIo + 0x10 + (bg - 2) * 8;
        int size = 128 << (cnt >> 14);

        u = (Reference(0x14 + (bg - 2) * 8) + Signed16(p[0]) * x + Signed16(p[1]) * line) >> 8;
        v = (Reference(0x16 + (bg - 2) * 8) + Signed16(p[2]) * x + Signed16(p[3]) * line) >> 8;
        if (cnt & 0x2000)
        {
            u &= size - 1;
            v &= size - 1;
        }
        if (u < 0 || v < 0 || u >= size || v >= size)
            return 0;
        at = map + v / 8 * (size / 8) + u / 8;
        if (at >= 0x10000)
            return 0;
        at = chars + sVram[at] * 64 + v % 8 * 8 + u % 8;
        return at < 0x10000 ? sVram[at] : 0;
    }

    width = cnt & 0x4000 ? 512 : 256;
    height = cnt & 0x8000 ? 512 : 256;
    u = (x + sIo[8 + bg * 2]) % width;
    v = (y + sIo[9 + bg * 2]) % height;
    block = u / 256 + v / 256 * (width / 256);
    at = (map + block * 0x800 + v % 256 / 8 * 64 + u % 256 / 8 * 2) & 0xFFFF;
    entry = sVram[at] | sVram[at + 1] << 8;
    a = entry & 0x400 ? 7 - u % 8 : u % 8;
    b = entry & 0x800 ? 7 - v % 8 : v % 8;
    if (cnt & 0x80)
    {
        at = chars + (entry & 1023) * 64 + b * 8 + a;
        return at < 0x10000 ? sVram[at] : 0;
    }
    at = chars + (entry & 1023) * 32 + b * 4 + a / 2;
    if (at >= 0x10000)
        return 0;
    a = a & 1 ? sVram[at] >> 4 : sVram[at] & 15;
    return a ? (entry >> 12) * 16 + a : 0;
}

/* A sprite's palette entry (from 256) at a screen pixel, or 0. */
static int RefSprite(int i, int x, int y)
{
    static const int widths[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    static const int heights[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
    unsigned a0 = sOam[i * 4], a1 = sOam[i * 4 + 1], a2 = sOam[i * 4 + 2];
    bool affine = a0 & 0x100, twice = affine && (a0 & 0x200), deep = a0 & 0x2000;
    int width, height, boxW, boxH, dx, dy, u, v, tile, rowTiles;
    uint32_t at;

    if ((!affine && (a0 & 0x200)) || a0 >> 14 == 3 || (a0 >> 10 & 3) == 3)
        return 0;
    width = widths[a0 >> 14][a1 >> 14];
    height = heights[a0 >> 14][a1 >> 14];
    boxW = twice ? width * 2 : width;
    boxH = twice ? height * 2 : height;
    dx = (a1 & 511) >= 256 ? x - ((int)(a1 & 511) - 512) : x - (int)(a1 & 511);
    dy = (y - (int)(a0 & 255)) & 255;
    if (dx < 0 || dx >= boxW || dy >= boxH)
        return 0;
    if (a0 & 0x1000)
    {
        dx -= x % ((sIo[0x26] >> 8 & 15) + 1);
        dy -= y % ((sIo[0x26] >> 12 & 15) + 1);
        dx = dx < 0 ? 0 : dx;
        dy = dy < 0 ? 0 : dy;
    }
    if (affine)
    {
        const uint16_t *m = sOam + (a1 >> 9 & 31) * 16;

        dx -= boxW / 2;
        dy -= boxH / 2;
        u = ((Signed16(m[3]) * dx + Signed16(m[7]) * dy) >> 8) + width / 2;
        v = ((Signed16(m[11]) * dx + Signed16(m[15]) * dy) >> 8) + height / 2;
        if (u < 0 || v < 0 || u >= width || v >= height)
            return 0;
    }
    else
    {
        u = a1 & 0x1000 ? width - 1 - dx : dx;
        v = a1 & 0x2000 ? height - 1 - dy : dy;
    }
    rowTiles = sIo[0] & 0x40 ? width / 8 * (deep ? 2 : 1) : 32;
    tile = (a2 & 1023) + v / 8 * rowTiles + u / 8 * (deep ? 2 : 1);
    at = (tile & 1023) * 32;
    if (deep)
    {
        u = sVram[0x10000 + ((at + v % 8 * 8 + u % 8) & 0x7FFF)];
        return u ? 256 + u : 0;
    }
    at += v % 8 * 4 + u % 8 / 2;
    u = u & 1 ? sVram[0x10000 + at] >> 4 : sVram[0x10000 + at] & 15;
    return u ? 256 + (int)(a2 >> 12) * 16 + u : 0;
}

static bool RefInside(int at, unsigned range, int end)
{
    int from = range >> 8, to = range & 255;

    if (from > to)
        return at >= from || at < to;
    return at >= from && at < (to > end ? end : to);
}

static uint16_t RefPixel(int x, int y)
{
    unsigned dispcnt = sIo[0], mode = dispcnt & 7, bld = sIo[0x28], effect = bld >> 6 & 3;
    unsigned show = 0x3F, shown = mode == 0 ? 15 : mode == 1 ? 7 : mode == 2 ? 12 : 0;
    int sprite = 0, spritePrio = 4, spriteMode = 0, found = 0;
    int entry[2] = { 0, 0 }, layer[2] = { 0, 0 };
    bool objWindow = false;
    int out = 0;

    if (dispcnt & 0x80)
        return 0x7FFF;
    for (int i = 0; i < 128 && (dispcnt & 0x1000); i++)
    {
        int e = RefSprite(i, x, y), prio = sOam[i * 4 + 2] >> 10 & 3;

        if (e && (sOam[i * 4] >> 10 & 3) == 2)
            objWindow = true;
        else if (e && prio < spritePrio)
        {
            sprite = e;
            spritePrio = prio;
            spriteMode = sOam[i * 4] >> 10 & 3;
        }
    }
    if (dispcnt & 0xE000)
    {
        show = sIo[0x25] & 0x3F;
        if ((dispcnt & 0x8000) && objWindow)
            show = sIo[0x25] >> 8 & 0x3F;
        if ((dispcnt & 0x4000) && RefInside(x, sIo[0x21], 240) && RefInside(y, sIo[0x23], 160))
            show = sIo[0x24] >> 8 & 0x3F;
        if ((dispcnt & 0x2000) && RefInside(x, sIo[0x20], 240) && RefInside(y, sIo[0x22], 160))
            show = sIo[0x24] & 0x3F;
    }
    for (int prio = 0; prio < 4; prio++)
    {
        if (sprite && spritePrio == prio && (show & 16) && found < 2)
        {
            entry[found] = sprite;
            layer[found++] = 16;
        }
        for (int bg = 0; bg < 4; bg++)
        {
            int e;

            if (!(dispcnt >> 8 & shown & 1 << bg) || (int)(sIo[4 + bg] & 3) != prio || !(show & 1 << bg))
                continue;
            e = RefBg(bg, x, y);
            if (e && found < 2)
            {
                entry[found] = e;
                layer[found++] = 1 << bg;
            }
        }
    }
    if (found < 2)
        layer[found] = 0x20;

    for (int shift = 0; shift < 15; shift += 5)
    {
        int a = sPalette[entry[0]] >> shift & 31, b = sPalette[entry[1]] >> shift & 31;
        int eva = sIo[0x29] & 31, evb = sIo[0x29] >> 8 & 31, evy = sIo[0x2A] & 31;
        bool below = bld >> 8 & layer[1] & 0x3F;
        bool semi = layer[0] == 16 && spriteMode == 1 && below;
        bool first = (bld & layer[0]) && (show & 0x20);

        eva = eva > 16 ? 16 : eva;
        evb = evb > 16 ? 16 : evb;
        evy = evy > 16 ? 16 : evy;
        if (semi || (first && effect == 1 && below))
            a = (a * eva + b * evb) / 16;
        else if (first && effect == 2)
            a += (31 - a) * evy / 16;
        else if (first && effect == 3)
            a -= a * evy / 16;
        out |= (a > 31 ? 31 : a) << shift;
    }
    return out;
}

/* ── Random screens ───────────────────────────────────────────────────────── */

enum { F_WIN = 1, F_BLEND = 2, F_OBJWIN = 4, F_AFFINE = 8, F_MOSAIC = 16, F_SPRITES = 32, F_ALL = 64 };

static unsigned Rnd(void)
{
    static uint32_t s = 1;

    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s >> 8;
}

static void RandomScreen(unsigned features)
{
    unsigned mode = features & F_AFFINE ? 1 + (Rnd() & 1) : 0;
    unsigned dispcnt = mode | (Rnd() & 1) << 6;

    for (int i = 0; i < 512; i++)
        sPalette[i] = Rnd() & 0x7FFF;
    /* A third of the tile rows blank, the rest with holes. */
    for (int i = 0; i < 0x18000; i += 4)
    {
        bool blank = Rnd() % 3 == 0;

        for (int j = 0; j < 4; j++)
            sVram[i + j] = blank ? 0 : Rnd() & Rnd();
    }
    memset(sIo, 0, sizeof(sIo));
    for (int bg = 0; bg < 4; bg++)
    {
        dispcnt |= (Rnd() % 4 != 0) << (8 + bg);
        sIo[4 + bg] = Rnd() & (features & F_MOSAIC ? 0xFFFF : 0xFFBF);
        sIo[8 + bg * 2] = Rnd() & 0x1FF;
        sIo[9 + bg * 2] = Rnd() & 0x1FF;
    }
    for (int i = 0; i < 2; i++)
    {
        for (int j = 0; j < 4; j++)
            sIo[0x10 + i * 8 + j] = Rnd() % 0x500 - 0x280;
        for (int j = 0; j < 2; j++)
        {
            uint32_t v = (Rnd() % 0x20000 - 0x8000) & 0x0FFFFFFF;

            sIo[0x14 + i * 8 + j * 2] = v;
            sIo[0x15 + i * 8 + j * 2] = v >> 16;
        }
    }
    for (int i = 0; i < 512; i++)
        sOam[i] = i % 4 == 3 ? Rnd() % 0x500 - 0x280 : Rnd();
    for (int i = 0; i < 128; i++)
    {
        unsigned kind = sOam[i * 4] >> 10 & 3;

        if ((kind == 2 && !(features & F_OBJWIN)) || (kind == 1 && !(features & F_BLEND)))
            sOam[i * 4] &= ~0x0C00;
        if (!(features & F_MOSAIC))
            sOam[i * 4] &= ~0x1000;
    }
    if (features & F_SPRITES)
        dispcnt |= 0x1000;
    if (features & F_WIN)
        dispcnt |= (1 + Rnd() % 3) << 13;
    if (features & F_OBJWIN)
        dispcnt |= 0x8000;
    for (int i = 0x20; i <= 0x26; i++)
        sIo[i] = Rnd();
    if (features & F_BLEND)
    {
        sIo[0x28] = Rnd() & 0x3FFF;
        sIo[0x29] = Rnd() & 0x1F1F;
        sIo[0x2A] = Rnd() & 0x1F;
    }
    sIo[0] = dispcnt;
}

int main(void)
{
    struct PpuMemory mem = { sVram, sPalette, sOam, sIo };
    int failures = 0;

    for (unsigned features = 0; features < F_ALL; features++)
    {
        unsigned long differing = 0;

        for (int n = 0; n < 8; n++)
        {
            RandomScreen(features);
            Ppu_BeginFrame(&mem);
            for (int y = 0; y < PPU_HEIGHT; y++)
            {
                uint16_t line[PPU_WIDTH];

                Ppu_DrawLine(&mem, y, line);
                for (int x = 0; x < PPU_WIDTH; x++)
                {
                    uint16_t want = RefPixel(x, y);

                    if ((line[x] & 0x7FFF) != want && differing++ == 0)
                        printf("(%d,%d) is %04X, should be %04X; DISPCNT %04X BLDCNT %04X\n",
                               x, y, line[x] & 0x7FFF, want, sIo[0], sIo[0x28]);
                }
            }
        }
        if (differing)
        {
            printf("^ with%s%s%s%s%s%s: %lu pixels differ\n",
                   features & F_WIN ? " windows" : "", features & F_BLEND ? " blending" : "",
                   features & F_OBJWIN ? " objwindow" : "", features & F_AFFINE ? " affine" : "",
                   features & F_MOSAIC ? " mosaic" : "", features & F_SPRITES ? " sprites" : "", differing);
            failures++;
        }
    }
    printf("ppu_test: %s (%d of %d feature sets differ)\n", failures ? "FAILED" : "passed", failures, F_ALL);
    return failures != 0;
}
