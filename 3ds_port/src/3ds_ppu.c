/*
 * Software GBA picture processor (see include/3ds_ppu.h).
 *
 * Each layer is painted from back to front into a line buffer. A layer writes
 * only its opaque pixels, a tile row at a time, and blank tile rows cost one
 * test. Most lines are painted straight into the line; a layer that a window
 * cuts, or whose brightness changes, is drawn on its own first. Only blending
 * needs to know what lies under a pixel: then the two topmost of each are kept.
 *
 * Built with -fno-strict-aliasing: tile rows are read as 32-bit words.
 */

#include <stdbool.h>
#include <string.h>

#include "3ds_ppu.h"

enum
{
    IO_DISPCNT = 0x00 / 2, IO_BG0CNT = 0x08 / 2, IO_BG0HOFS = 0x10 / 2,
    IO_BG2PA = 0x20 / 2, IO_BG2X = 0x28 / 2,
    IO_WIN0H = 0x40 / 2, IO_WIN0V = 0x44 / 2, IO_WININ = 0x48 / 2, IO_WINOUT = 0x4A / 2,
    IO_MOSAIC = 0x4C / 2, IO_BLDCNT = 0x50 / 2, IO_BLDALPHA = 0x52 / 2, IO_BLDY = 0x54 / 2,
};

#define OPAQUE      0x8000
#define LAYER_OBJ   0x10
#define LAYER_BD    0x20
/* In the layer byte of a semi-transparent sprite's pixel, beside LAYER_OBJ. */
#define LAYER_SEMI  0x40
#define WIN_EFFECTS 0x20

/* Tiles hang over both ends of the line by up to seven pixels. */
#define PAD 8
#define BUFFER (PAD + PPU_MAX_WIDTH + PAD)

struct Sprite
{
    uint16_t attr0, attr1, attr2;
    uint8_t width, height;        /* of the picture */
    uint8_t boxWidth, boxHeight;  /* on screen: doubled for double-size affine */
};

/* Pixels drawn left and right of the GBA's, and the line with them. Everywhere
 * below x counts from the first pixel drawn. */
static int sMargin, sWidth = PPU_WIDTH;

static struct Sprite sSprites[128];
static int sSpriteCount;
static bool sHasObjWindow;

/* BG2 and BG3's internal reference points: loaded from the registers at the
 * top of the frame or when the game writes them, stepped by PB/PD each line. */
static int32_t sRefX[2], sRefY[2];
static uint32_t sSeenX[2], sSeenY[2];

static uint32_t Read32(const volatile uint16_t *io, int index)
{
    return io[index] | ((uint32_t)io[index + 1] << 16);
}

static int32_t SignExtend28(uint32_t value)
{
    return (int32_t)(value << 4) >> 4;
}

void Ppu_SetMargin(int margin)
{
    sMargin = margin;
    sWidth = PPU_WIDTH + 2 * margin;
}

void Ppu_BeginFrame(const struct PpuMemory *mem)
{
    static const uint8_t sizes[3][4][2] = {
        { { 8, 8 }, { 16, 16 }, { 32, 32 }, { 64, 64 } },
        { { 16, 8 }, { 32, 8 }, { 32, 16 }, { 64, 32 } },
        { { 8, 16 }, { 8, 32 }, { 16, 32 }, { 32, 64 } },
    };

    sSpriteCount = 0;
    sHasObjWindow = false;
    for (int i = 0; i < 128; i++)
    {
        const uint16_t *oam = mem->oam + i * 4;
        unsigned attr0 = oam[0], attr1 = oam[1];
        unsigned shape = attr0 >> 14, mode = (attr0 >> 10) & 3;
        bool affine = attr0 & 0x100, doubled = attr0 & 0x200;
        struct Sprite *s;

        if ((!affine && doubled) || shape == 3 || mode == 3)
            continue;
        s = &sSprites[sSpriteCount++];
        s->attr0 = attr0;
        s->attr1 = attr1;
        s->attr2 = oam[2];
        s->width = sizes[shape][attr1 >> 14][0];
        s->height = sizes[shape][attr1 >> 14][1];
        s->boxWidth = s->width << (affine && doubled);
        s->boxHeight = s->height << (affine && doubled);
        if (mode == 2)
            sHasObjWindow = true;
    }
    for (int i = 0; i < 2; i++)
    {
        sSeenX[i] = Read32(mem->io, IO_BG2X + i * 8);
        sSeenY[i] = Read32(mem->io, IO_BG2X + 2 + i * 8);
        sRefX[i] = SignExtend28(sSeenX[i]);
        sRefY[i] = SignExtend28(sSeenY[i]);
    }
}

/* ── Backgrounds ──────────────────────────────────────────────────────────── */

/* Paints a text background's opaque pixels into dst (dst[0] is screen x 0). */
static void DrawTextBg(const struct PpuMemory *mem, int bg, unsigned cnt, int line, uint16_t *dst)
{
    const uint16_t *pal = mem->palette;
    unsigned hofs = (mem->io[IO_BG0HOFS + bg * 2] - sMargin) & 0x1FF;
    unsigned y = (line + mem->io[IO_BG0HOFS + 1 + bg * 2]) & 0x1FF;
    unsigned size = cnt >> 14;
    uint32_t charBase = ((cnt >> 2) & 3) * 0x4000;
    uint32_t mapBase = ((cnt >> 8) & 0x1F) * 0x800;
    const uint16_t *rows[2];
    unsigned column = hofs >> 3, fineY = y & 7;

    if ((size & 2) && (y & 0x100))
        mapBase += (size == 3) ? 0x1000 : 0x800;
    mapBase += ((y >> 3) & 31) * 64;
    rows[0] = (const uint16_t *)(mem->vram + (mapBase & 0xFFFF));
    rows[1] = (size & 1) ? (const uint16_t *)(mem->vram + ((mapBase + 0x800) & 0xFFFF)) : rows[0];

    for (int x = -(int)(hofs & 7); x < sWidth; x += 8, column++)
    {
        unsigned entry = rows[(column >> 5) & 1][column & 31];
        unsigned row = (entry & 0x800) ? 7 - fineY : fineY;
        uint16_t *d = dst + x;

        if (cnt & 0x80)
        {
            uint32_t at = charBase + (entry & 0x3FF) * 64 + row * 8;
            const uint8_t *t = mem->vram + at;

            if (at >= 0x10000 || (((const uint32_t *)t)[0] | ((const uint32_t *)t)[1]) == 0)
                continue;
            if (entry & 0x400)
            {
                for (int i = 0; i < 8; i++)
                    if (t[7 - i] != 0)
                        d[i] = pal[t[7 - i]] | OPAQUE;
            }
            else
            {
                for (int i = 0; i < 8; i++)
                    if (t[i] != 0)
                        d[i] = pal[t[i]] | OPAQUE;
            }
        }
        else
        {
            uint32_t at = charBase + (entry & 0x3FF) * 32 + row * 4;
            const uint16_t *p = pal + (entry >> 12) * 16;
            uint32_t bits;

            if (at >= 0x10000 || (bits = *(const uint32_t *)(mem->vram + at)) == 0)
                continue;
            if (entry & 0x400)
            {
                for (d += 7; bits != 0; bits >>= 4, d--)
                    if (bits & 15)
                        *d = p[bits & 15] | OPAQUE;
            }
            else
            {
                for (; bits != 0; bits >>= 4, d++)
                    if (bits & 15)
                        *d = p[bits & 15] | OPAQUE;
            }
        }
    }
}

static void DrawAffineBg(const struct PpuMemory *mem, int bg, unsigned cnt, uint16_t *dst)
{
    const volatile uint16_t *params = mem->io + IO_BG2PA + (bg - 2) * 8;
    int32_t pa = (int16_t)params[0], pc = (int16_t)params[2];
    int32_t x = sRefX[bg - 2] - sMargin * pa, y = sRefY[bg - 2] - sMargin * pc;
    unsigned shift = 7 + (cnt >> 14);
    unsigned mask = (1u << shift) - 1;
    const uint8_t *map = mem->vram + ((cnt >> 8) & 0x1F) * 0x800;
    const uint8_t *tiles = mem->vram + ((cnt >> 2) & 3) * 0x4000;
    bool wrap = cnt & 0x2000;

    for (int i = 0; i < sWidth; i++, x += pa, y += pc)
    {
        unsigned tx = x >> 8, ty = y >> 8;
        uint32_t mapAt, at;
        unsigned pixel;

        if (wrap)
        {
            tx &= mask;
            ty &= mask;
        }
        else if (tx > mask || ty > mask)
            continue;
        mapAt = ((ty >> 3) << (shift - 3)) + (tx >> 3);
        if (map + mapAt >= mem->vram + 0x10000)
            continue;
        at = map[mapAt] * 64u + (ty & 7) * 8 + (tx & 7);
        if (tiles + at >= mem->vram + 0x10000)
            continue;
        pixel = tiles[at];
        if (pixel != 0)
            dst[i] = mem->palette[pixel] | OPAQUE;
    }
}

static void DrawBg(const struct PpuMemory *mem, int bg, unsigned cnt, int line, bool affine,
                   uint16_t *dst)
{
    if (affine)
        DrawAffineBg(mem, bg, cnt, dst);
    else
        DrawTextBg(mem, bg, cnt, line, dst);
}

/* A background with mosaic, or one whose pixels must be looked at again: drawn
 * on its own into buf, where a pixel not drawn is 0. */
static void DrawBgAlone(const struct PpuMemory *mem, int bg, unsigned cnt, int line, bool affine,
                        uint16_t *buf)
{
    unsigned mosaic = (cnt & 0x40) ? mem->io[IO_MOSAIC] : 0;
    int stepX = (mosaic & 15) + 1, stepY = ((mosaic >> 4) & 15) + 1;

    memset(buf, 0, BUFFER * sizeof(*buf));
    DrawBg(mem, bg, cnt, line - line % stepY, affine, buf + PAD);
    if (stepX > 1)
    {
        for (int x = 0; x < sWidth; x++)
            buf[PAD + x] = buf[PAD + x - x % stepX];
    }
}

/* ── Sprites ──────────────────────────────────────────────────────────────── */

/* One line of all the sprites: the winning colour of each pixel, and beside it
 * its priority and whether it is semi-transparent (LAYER_SEMI). */
struct ObjLine
{
    uint16_t color[BUFFER];
    uint8_t attr[BUFFER];
    uint8_t window[BUFFER];
    uint8_t priorities;   /* bit n: some pixel has priority n */
    bool semi;
};

static void PutSpritePixel(struct ObjLine *obj, int x, unsigned mode, unsigned attr, uint16_t color)
{
    if (mode == 2)
        obj->window[x] = 1;
    /* The lower priority number wins, and between equals the earlier sprite. */
    else if (obj->color[x] == 0 || (attr & 3) < (obj->attr[x] & 3))
    {
        obj->color[x] = color | OPAQUE;
        obj->attr[x] = attr;
    }
}

static void DrawSprite(const struct PpuMemory *mem, const struct Sprite *s, int line, bool map1D,
                       struct ObjLine *obj)
{
    const uint8_t *tiles = mem->vram + 0x10000;
    const uint16_t *pal = mem->palette + 256;
    unsigned mode = (s->attr0 >> 10) & 3;
    unsigned attr = ((s->attr2 >> 10) & 3) | (mode == 1 ? LAYER_SEMI : 0);
    bool is8bpp = s->attr0 & 0x2000;
    unsigned tile = s->attr2 & 0x3FF;
    unsigned tileRow = map1D ? (s->width >> 3) << is8bpp : 32;
    int left = s->attr1 & 0x1FF;
    int row = (line - (s->attr0 & 0xFF)) & 0xFF;

    if (left >= 256)
        left -= 512;
    left += sMargin;
    if (left >= sWidth || left + s->boxWidth <= 0)
        return;
    if (mode != 2)
    {
        obj->priorities |= 1 << (attr & 3);
        if (mode == 1)
            obj->semi = true;
    }
    if (!is8bpp)
        pal += (s->attr2 >> 12) * 16;

    if (!(s->attr0 & 0x1100))
    {
        /* Neither affine nor mosaic: whole tile rows. */
        bool flipX = s->attr1 & 0x1000;
        unsigned y = (s->attr1 & 0x2000) ? s->height - 1 - row : row;
        unsigned base = tile + (y >> 3) * tileRow;

        for (int column = 0; column < s->width >> 3; column++)
        {
            unsigned from = flipX ? (s->width >> 3) - 1 - column : column;
            uint32_t at = ((base + (from << is8bpp)) & 0x3FF) * 32;
            int x = left + column * 8;

            if (x <= -8 || x >= sWidth)
                continue;
            x += PAD;
            if (is8bpp)
            {
                const uint8_t *t = tiles + ((at + (y & 7) * 8) & 0x7FFF);

                for (int i = 0; i < 8; i++)
                {
                    unsigned pixel = t[flipX ? 7 - i : i];

                    if (pixel != 0)
                        PutSpritePixel(obj, x + i, mode, attr, pal[pixel]);
                }
            }
            else
            {
                uint32_t bits = *(const uint32_t *)(tiles + at + (y & 7) * 4);
                int step = flipX ? -1 : 1;

                for (x += flipX ? 7 : 0; bits != 0; bits >>= 4, x += step)
                    if (bits & 15)
                        PutSpritePixel(obj, x, mode, attr, pal[bits & 15]);
            }
        }
    }
    else
    {
        unsigned mosaic = (s->attr0 & 0x1000) ? mem->io[IO_MOSAIC] >> 8 : 0;
        int stepX = (mosaic & 15) + 1, stepY = ((mosaic >> 4) & 15) + 1;
        int pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        int halfWidth = s->boxWidth / 2, dy;

        if (s->attr0 & 0x100)
        {
            const uint16_t *matrix = mem->oam + ((s->attr1 >> 9) & 31) * 16;

            pa = (int16_t)matrix[3];
            pb = (int16_t)matrix[7];
            pc = (int16_t)matrix[11];
            pd = (int16_t)matrix[15];
        }
        else
        {
            /* Flips as a matrix: pixel n comes from width - 1 - n, hence the
             * correction below. */
            if (s->attr1 & 0x1000)
                pa = -0x100;
            if (s->attr1 & 0x2000)
                pd = -0x100;
        }
        /* Mosaic works on screen lines and never reaches above the sprite. */
        dy = row - line % stepY;
        if (dy < 0)
            dy = 0;
        dy -= s->boxHeight / 2;
        for (int i = 0; i < s->boxWidth; i++)
        {
            int x = left + i, dx;
            int tx, ty;
            unsigned pixel, at;

            if (x < 0 || x >= sWidth)
                continue;
            dx = i - x % stepX;
            if (dx < 0)
                dx = 0;
            dx -= halfWidth;
            tx = ((pa * dx + pb * dy) >> 8) + s->width / 2 - (!(s->attr0 & 0x100) && pa < 0);
            ty = ((pc * dx + pd * dy) >> 8) + s->height / 2 - (!(s->attr0 & 0x100) && pd < 0);
            if ((unsigned)tx >= s->width || (unsigned)ty >= s->height)
                continue;
            at = ((tile + (ty >> 3) * tileRow + ((tx >> 3) << is8bpp)) & 0x3FF) * 32;
            if (is8bpp)
                pixel = tiles[(at + (ty & 7) * 8 + (tx & 7)) & 0x7FFF];
            else
                pixel = (tiles[at + (ty & 7) * 4 + ((tx & 7) >> 1)] >> ((tx & 1) * 4)) & 15;
            if (pixel != 0)
                PutSpritePixel(obj, PAD + x, mode, attr, pal[pixel]);
        }
    }
}

/* False if no sprite touches this line. */
static bool DrawSprites(const struct PpuMemory *mem, int line, bool map1D, struct ObjLine *obj)
{
    bool any = false;

    for (int i = 0; i < sSpriteCount; i++)
    {
        const struct Sprite *s = &sSprites[i];

        if (((line - s->attr0) & 0xFF) >= s->boxHeight)
            continue;
        if (!any)
        {
            memset(obj, 0, sizeof(*obj));
            any = true;
        }
        DrawSprite(mem, s, line, map1D, obj);
    }
    return any;
}

/* ── Windows ──────────────────────────────────────────────────────────────── */

static void FillWindow(const struct PpuMemory *mem, int window, int line, unsigned layers, uint8_t *mask)
{
    unsigned h = mem->io[IO_WIN0H + window], v = mem->io[IO_WIN0V + window];
    int left = h >> 8, right = h & 0xFF, top = v >> 8, bottom = v & 0xFF;

    /* A window whose end comes before its start wraps round the screen. */
    if (top <= bottom ? (line < top || line >= bottom) : (line < top && line >= bottom))
        return;
    /* The GBA's edges are the line's. */
    left = left == 0 ? 0 : left >= PPU_WIDTH ? sWidth : left + sMargin;
    right = right == 0 ? 0 : right >= PPU_WIDTH ? sWidth : right + sMargin;
    if (h >> 8 <= (h & 0xFF))
    {
        if (left < right)
            memset(mask + left, layers, right - left);
    }
    else
    {
        memset(mask, layers, right);
        if (left < sWidth)
            memset(mask + left, layers, sWidth - left);
    }
}

/* ── Colour effects ───────────────────────────────────────────────────────── */

/* The three 5-bit channels of a colour spread over a word, five bits apart, so
 * one multiplication scales all of them: red 0-4, blue 10-14, green 21-25. */
#define SPREAD(c) (((c) | ((uint32_t)(c) << 16)) & 0x03E07C1F)
#define GATHER(s) ((uint16_t)((s) | ((s) >> 16)))

static inline uint16_t Blend(uint16_t a, uint16_t b, unsigned eva, unsigned evb)
{
    uint32_t sum = ((SPREAD(a) * eva + SPREAD(b) * evb) >> 4) & 0x07E0FC3F;
    /* A channel above 31 has its sixth bit set: fill its lower five. */
    uint32_t over = sum & 0x04008020;

    sum = (sum | (over - (over >> 5))) & 0x03E07C1F;
    return GATHER(sum) & 0x7FFF;
}

static inline uint16_t Brighten(uint16_t c, unsigned evy)
{
    uint32_t s = SPREAD(c);

    s += (((0x03E07C1F - s) * evy) >> 4) & 0x03E07C1F;
    return GATHER(s) & 0x7FFF;
}

static inline uint16_t Darken(uint16_t c, unsigned evy)
{
    uint32_t s = SPREAD(c);

    s -= ((s * evy) >> 4) & 0x03E07C1F;
    return GATHER(s) & 0x7FFF;
}

/* Effect 2 brightens, effect 3 darkens. */
static inline uint16_t Shade(uint16_t c, unsigned effect, unsigned evy)
{
    return effect == 2 ? Brighten(c, evy) : Darken(c, evy);
}

static unsigned Coefficient(unsigned value)
{
    value &= 0x1F;
    return value > 16 ? 16 : value;
}

/* ── Composition ──────────────────────────────────────────────────────────── */

/* A pixel and the layer it came from, in one word: colour in the low half. */
#define CELL(color, layer) ((uint32_t)(color) | (uint32_t)(layer) << 16)
#define CELL_LAYER(cell)   ((cell) >> 16)

static bool SameAcross(const uint8_t *mask)
{
    uint32_t first = mask[0] * 0x01010101u, differ = 0;

    for (int x = 0; x < sWidth; x += 4)
        differ |= *(const uint32_t *)(mask + x) ^ first;
    return differ == 0;
}

void Ppu_DrawLine(const struct PpuMemory *mem, int line, uint16_t *out)
{
    static uint16_t sLine[BUFFER], sBg[BUFFER];
    static uint8_t sMask[PPU_MAX_WIDTH] __attribute__((aligned(4)));
    static struct ObjLine sObj;
    static uint32_t sTop[PPU_MAX_WIDTH], sSecond[PPU_MAX_WIDTH];
    const volatile uint16_t *io = mem->io;
    unsigned dispcnt = io[IO_DISPCNT], mode = dispcnt & 7;
    unsigned bldcnt = io[IO_BLDCNT], effect = (bldcnt >> 6) & 3;
    unsigned target1 = bldcnt & 0x3F, target2 = (bldcnt >> 8) & 0x3F;
    unsigned evy = Coefficient(io[IO_BLDY]);
    unsigned enabled = (dispcnt >> 8) & 0x0F, affine = 0;
    unsigned cnt[4];
    uint16_t backdrop = mem->palette[0] & 0x7FFF;
    bool windows, objects = false;

    if (mode == 1)
    {
        enabled &= 0x7;
        affine = 0x4;
    }
    else if (mode == 2)
    {
        enabled &= 0xC;
        affine = 0xC;
    }
    else if (mode != 0)
        enabled = 0;

    /* Step the affine backgrounds whether or not they show. */
    for (int i = 0; i < 2; i++)
    {
        uint32_t x = Read32(io, IO_BG2X + i * 8), y = Read32(io, IO_BG2X + 2 + i * 8);

        if (x != sSeenX[i])
        {
            sSeenX[i] = x;
            sRefX[i] = SignExtend28(x);
        }
        if (y != sSeenY[i])
        {
            sSeenY[i] = y;
            sRefY[i] = SignExtend28(y);
        }
    }

    if (dispcnt & 0x80)   /* forced blank: white */
    {
        for (int x = 0; x < sWidth; x++)
            out[x] = 0x7FFF;
        goto step;
    }

    for (int bg = 0; bg < 4; bg++)
        cnt[bg] = io[IO_BG0CNT + bg];
    if (dispcnt & 0x1000)
        objects = DrawSprites(mem, line, dispcnt & 0x40, &sObj);

    windows = dispcnt & 0xE000;
    if (windows)
    {
        unsigned winin = io[IO_WININ], winout = io[IO_WINOUT];

        memset(sMask, winout & 0x3F, sizeof(sMask));
        if ((dispcnt & 0x8000) && objects && sHasObjWindow)
        {
            for (int x = 0; x < sWidth; x++)
                if (sObj.window[PAD + x])
                    sMask[x] = (winout >> 8) & 0x3F;
        }
        if (dispcnt & 0x4000)
            FillWindow(mem, 1, line, (winin >> 8) & 0x3F, sMask);
        if (dispcnt & 0x2000)
            FillWindow(mem, 0, line, winin & 0x3F, sMask);
        /* Most lines lie wholly inside or outside the windows: then the mask
         * only switches layers, and the pixels need not look at it. */
        if (SameAcross(sMask))
        {
            windows = false;
            enabled &= sMask[0];
            if (!(sMask[0] & LAYER_OBJ))
                objects = false;
            if (!(sMask[0] & WIN_EFFECTS))
                target1 = 0;
        }
    }

    if ((effect == 1 && target1 != 0 && target2 != 0) || (objects && sObj.semi && target2 != 0))
    {
        /* Blending: keep the two topmost cells of each pixel. */
        unsigned eva = Coefficient(io[IO_BLDALPHA]), evb = Coefficient(io[IO_BLDALPHA] >> 8);

        for (int x = 0; x < sWidth; x++)
        {
            sTop[x] = CELL(backdrop, LAYER_BD);
            sSecond[x] = 0;   /* nothing is under the backdrop */
        }
        for (int prio = 3; prio >= 0; prio--)
        {
            for (int bg = 3; bg >= 0; bg--)
            {
                if (!(enabled & (1 << bg)) || (cnt[bg] & 3) != (unsigned)prio)
                    continue;
                DrawBgAlone(mem, bg, cnt[bg], line, affine & (1 << bg), sBg);
                for (int x = 0; x < sWidth; x++)
                {
                    unsigned color = sBg[PAD + x];

                    if (color != 0 && (!windows || (sMask[x] & (1 << bg))))
                    {
                        sSecond[x] = sTop[x];
                        sTop[x] = CELL(color, 1 << bg);
                    }
                }
            }
            if (objects && (sObj.priorities & (1 << prio)))
            {
                for (int x = 0; x < sWidth; x++)
                {
                    unsigned color = sObj.color[PAD + x];

                    if (color != 0 && (sObj.attr[PAD + x] & 3) == prio
                     && (!windows || (sMask[x] & LAYER_OBJ)))
                    {
                        sSecond[x] = sTop[x];
                        sTop[x] = CELL(color, LAYER_OBJ | (sObj.attr[PAD + x] & LAYER_SEMI));
                    }
                }
            }
        }
        for (int x = 0; x < sWidth; x++)
        {
            uint16_t color = (uint16_t)sTop[x];
            unsigned layer = CELL_LAYER(sTop[x]);

            /* A semi-transparent sprite blends with what is under it whatever
             * the effect selected, and whatever the window says. */
            if ((layer & LAYER_SEMI) && (CELL_LAYER(sSecond[x]) & target2))
                color = Blend(color, (uint16_t)sSecond[x], eva, evb);
            else if ((layer & target1) && (!windows || (sMask[x] & WIN_EFFECTS)))
            {
                if (effect == 1)
                {
                    if (CELL_LAYER(sSecond[x]) & target2)
                        color = Blend(color, (uint16_t)sSecond[x], eva, evb);
                }
                else if (effect != 0)
                    color = Shade(color, effect, evy);
            }
            out[x] = color;
        }
    }
    else
    {
        /* No pixel depends on what is under it: paint back to front. Brightness
         * is applied as a layer is painted. */
        uint16_t *dst = sLine + PAD;
        unsigned shaded = effect >= 2 && evy != 0 ? target1 : 0;

        if (!(shaded & LAYER_BD) || !windows)
        {
            if (shaded & LAYER_BD)
                backdrop = Shade(backdrop, effect, evy);
            for (int x = 0; x < sWidth; x++)
                dst[x] = backdrop;
        }
        else
        {
            uint16_t shade = Shade(backdrop, effect, evy);

            for (int x = 0; x < sWidth; x++)
                dst[x] = (sMask[x] & WIN_EFFECTS) ? shade : backdrop;
        }
        for (int prio = 3; prio >= 0; prio--)
        {
            for (int bg = 3; bg >= 0; bg--)
            {
                unsigned bit = 1 << bg;

                if (!(enabled & bit) || (cnt[bg] & 3) != (unsigned)prio)
                    continue;
                if (!windows && !(shaded & bit) && !(cnt[bg] & 0x40))
                {
                    DrawBg(mem, bg, cnt[bg], line, affine & bit, dst);
                    continue;
                }
                DrawBgAlone(mem, bg, cnt[bg], line, affine & bit, sBg);
                for (int x = 0; x < sWidth; x++)
                {
                    uint16_t color = sBg[PAD + x];

                    if (color == 0 || (windows && !(sMask[x] & bit)))
                        continue;
                    if ((shaded & bit) && (!windows || (sMask[x] & WIN_EFFECTS)))
                        color = Shade(color, effect, evy);
                    dst[x] = color;
                }
            }
            if (objects && (sObj.priorities & (1 << prio)))
            {
                for (int x = 0; x < sWidth; x++)
                {
                    uint16_t color = sObj.color[PAD + x];

                    if (color == 0 || (sObj.attr[PAD + x] & 3) != prio
                     || (windows && !(sMask[x] & LAYER_OBJ)))
                        continue;
                    if ((shaded & LAYER_OBJ) && (!windows || (sMask[x] & WIN_EFFECTS)))
                        color = Shade(color, effect, evy);
                    dst[x] = color;
                }
            }
        }
        memcpy(out, dst, sWidth * sizeof(*out));
    }

step:
    for (int i = 0; i < 2; i++)
    {
        sRefX[i] += (int16_t)io[IO_BG2PA + 1 + i * 8];
        sRefY[i] += (int16_t)io[IO_BG2PA + 3 + i * 8];
    }
}
