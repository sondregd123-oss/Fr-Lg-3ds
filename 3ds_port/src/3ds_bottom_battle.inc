/*
 * The touch menu in a battle (included by 3ds_bottom.c): FIGHT, BAG, POKeMON
 * and RUN, the moves, the target in a double battle, and YES and NO. While the
 * turn plays out there is the backdrop alone.
 *
 * The game's own menus stay on the top screen and do the work: a tap moves the
 * game's cursor and presses A for it, where the game reads its buttons
 * (Port_Battle*, compat/port_touch.h).
 *
 * The layout, measures, colours and lettering are Emerald 3DS 0.5's, adapted
 * from its 3ds_bottom_ui.c (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0). The backdrop and
 * the icons (3ds_bottom_battle_backdrop.bin, 3ds_bottom_battle_art.bin) are
 * from its scripts/gen_battle_art.py. Changes: the plates are made by
 * 3ds_bottom_plate.inc, the labels and plates are made ahead one a step, FIGHT
 * has Charizard on it, and YES and NO are new.
 */

__asm__(".pushsection .rodata\n.balign 4\nsBattleBackdrop: .incbin \"src/3ds_bottom_battle_backdrop.bin\"\n"
        ".balign 4\nsBattleArt: .incbin \"src/3ds_bottom_battle_art.bin\"\n.popsection");
extern const u16 sBattleBackdrop[SCREEN_W * SCREEN_H] __asm__("sBattleBackdrop");
extern const u8 sBattleArt[] __asm__("sBattleArt");

static const Rgb sHueFight = {230, 52, 56}, sHueBag = {240, 178, 36}, sHueMon = {36, 172, 96},
                 sHueRun = {40, 112, 226}, sHueBall = {140, 76, 200}, sHueCancel = {88, 104, 130},
                 sHueEmpty = {150, 150, 158}, sPureWhite = {255, 255, 255};

/* A colour at keep/100 of its brightness. */
static Rgb Shade(Rgb c, int keep)
{
    return (Rgb){ c.r * keep / 100, c.g * keep / 100, c.b * keep / 100 };
}

/* A plate's labels: outlined in its dark tone, shadowed darker still. */
#define PLATE_DARK(c)   Shade(c, 38)
#define PLATE_SHADOW(c) Shade(c, 27)

static Rgb RgbOf(u16 c)
{
    return (Rgb){ (c >> 11) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31 };
}

/* x / 255, rounded. */
static int Div255(int x)
{
    return (x + 128 + ((x + 128) >> 8)) >> 8;
}

/* What is left of a pixel, and what is added to it. */
static void Over(int x, int y, int alpha, int r, int g, int b)
{
    u16 *out = &sCanvas[x * SCREEN_H + SCREEN_H - 1 - y];
    Rgb under = RgbOf(*out);

    *out = PackRgb(min(255, Div255(under.r * (255 - alpha)) + r), min(255, Div255(under.g * (255 - alpha)) + g),
                   min(255, Div255(under.b * (255 - alpha)) + b));
}

static bool Clipped(int x, int y)
{
    return x < sClip.left || x >= sClip.right || y < sClip.top || y >= sClip.bottom;
}

static bool Drawing(void)
{
    return sClip.right > sClip.left;
}

/* ── Smooth lettering ─────────────────────────────────────────────────────── */

/*
 * The game's letters enlarged to k quarter pixels a pixel, with a round outline
 * and, for some, a soft shadow. Made at four times the size - the letters, a
 * blurred and hardened outline merged with a wider copy, the outline moved down
 * and blurred for the shadow - and averaged down. Each is made once and kept.
 */
#define LABEL_PAD 4 /* pixels of the font round the text */
#define LABELS    32

typedef struct
{
    u8 text[24], font, k, hasShadow;
    Rgb ink, outline, shadow;
} LabelSpec;

static struct Label { LabelSpec spec; u32 used; u16 w, h; u8 *pixels; } sLabels[LABELS];
static u32 sLabelClock;

static void BlurRows(const u8 *src, u8 *dst, int w, int h, int radius)
{
    u32 inv = (65536u + 2 * radius) / (2 * radius + 1);

    for (int y = 0; y < h; y++, src += w, dst += w)
    {
        int sum = 0;

        for (int i = -radius; i <= radius; i++)
            sum += src[max(0, min(i, w - 1))];
        for (int x = 0; x < w; x++)
        {
            dst[x] = ((u32)sum * inv) >> 16;
            sum += src[min(x + radius + 1, w - 1)] - src[max(x - radius, 0)];
        }
    }
}

static void BlurColumns(const u8 *src, u8 *dst, int w, int h, int radius, int *sums)
{
    u32 inv = (65536u + 2 * radius) / (2 * radius + 1);

    memset(sums, 0, w * sizeof(int));
    for (int i = -radius; i <= radius; i++)
        for (int x = 0; x < w; x++)
            sums[x] += src[max(0, min(i, h - 1)) * w + x];
    for (int y = 0; y < h; y++, dst += w)
    {
        const u8 *add = src + min(y + radius + 1, h - 1) * w, *sub = src + max(y - radius, 0) * w;

        for (int x = 0; x < w; x++)
        {
            dst[x] = ((u32)sums[x] * inv) >> 16;
            sums[x] += add[x] - sub[x];
        }
    }
}

/* Three box blurs are nearly a Gaussian. */
static void Blur(u8 *image, u8 *spare, int w, int h, float sigma, int *sums)
{
    int radius = (int)((sqrtf(4.0f * sigma * sigma + 1.0f) - 1.0f) / 2.0f + 0.5f);

    for (int i = 0; i < 3; i++)
    {
        BlurRows(image, spare, w, h, radius);
        BlurColumns(spare, image, w, h, radius, sums);
    }
}

/* Set pixels spread to a square round them. */
static void Widen(const u8 *src, u8 *dst, u8 *spare, int w, int h, int radius)
{
    for (int y = 0; y < h; y++)
        for (int x = 0, last = -1000; x < w + radius; x++)
        {
            if (x < w && src[y * w + x] != 0)
                last = x;
            if (x >= radius)
                spare[y * w + x - radius] = x - last <= 2 * radius ? 255 : 0;
        }
    for (int x = 0; x < w; x++)
        for (int y = 0, last = -1000; y < h + radius; y++)
        {
            if (y < h && spare[y * w + x] != 0)
                last = y;
            if (y >= radius)
                dst[(y - radius) * w + x] = y - last <= 2 * radius ? 255 : 0;
        }
}

static bool MakeLabel(struct Label *label)
{
    const LabelSpec *s = &label->spec;
    int k = s->k, r = max(k, 4), w = (Width(s->text, s->font) + 2 * LABEL_PAD) * k, h = (16 + 2 * LABEL_PAD) * k;
    int at = LABEL_PAD, area = w * h;
    u8 *ink = calloc(area, 4), *ring = ink + area, *shadow = ring + area, *spare = shadow + area;
    int *sums = malloc(w * sizeof(int));

    free(label->pixels);
    label->w = (w + 3) / 4;
    label->h = (h + 3) / 4;
    label->pixels = calloc(label->w * label->h, 4);
    if (ink == NULL || sums == NULL || label->pixels == NULL)
    {
        free(ink);
        free(sums);
        free(label->pixels);
        label->pixels = NULL;
        return false;
    }
    for (int i = 0; !TextEnds(s->text, i); i++)
    {
        Glyph(s->text[i], s->font);
        for (int gy = 0; gy < min(gGlyphInfo.height, 16); gy++)
            for (int gx = 0; gx < min(gGlyphInfo.width, 16); gx++)
                if (GlyphPixel(gx, gy) == 1)
                    for (int dy = 0; dy < k; dy++)
                        memset(ink + ((LABEL_PAD + gy) * k + dy) * w + (at + gx) * k, 255, k);
        at += gGlyphInfo.width;
    }
    memcpy(ring, ink, area);
    Blur(ring, spare, w, h, r * 0.55f, sums);
    Widen(ink, shadow, spare, w, h, (int)(r * 0.7f + 0.5f));
    for (int i = 0; i < area; i++)
        ring[i] = max(shadow[i], ring[i] > 18 ? 255 : ring[i] * 14);
    memset(shadow, 0, area);
    if (s->hasShadow)
    {
        int drop = (int)(4.8f * max(k / 5.0f, 1.0f) + 0.5f);

        memcpy(shadow + drop * w, ring, (h - drop) * w);
        Blur(shadow, spare, w, h, 3.2f, sums);
        for (int i = 0; i < area; i++)
            shadow[i] = (shadow[i] * 39322u) >> 16;
    }
    for (int oy = 0; oy < label->h; oy++)
        for (int ox = 0; ox < label->w; ox++)
        {
            u8 *out = label->pixels + (oy * label->w + ox) * 4;
            int a = 0, cr = 0, cg = 0, cb = 0;

            for (int y = oy * 4; y < min(oy * 4 + 4, h); y++)
                for (int x = ox * 4; x < min(ox * 4 + 4, w); x++)
                {
                    int i = y * w + x, in = ring[i], alpha = max(in, shadow[i]);
                    Rgb c = s->ink;

                    if (alpha == 0)
                        continue;
                    if (ink[i] == 0)
                        c = (Rgb){ Div255(s->shadow.r * (255 - in) + s->outline.r * in),
                                   Div255(s->shadow.g * (255 - in) + s->outline.g * in),
                                   Div255(s->shadow.b * (255 - in) + s->outline.b * in) };
                    a += alpha;
                    cr += c.r * alpha;
                    cg += c.g * alpha;
                    cb += c.b * alpha;
                }
            out[0] = a / 16;
            out[1] = cr / (255 * 16);
            out[2] = cg / (255 * 16);
            out[3] = cb / (255 * 16);
        }
    free(ink);
    free(sums);
    return true;
}

/* Text with its top left at (x, y). */
static void Label(const u8 *text, int x, int y, int font, int k, Rgb ink, Rgb outline, const Rgb *shadow)
{
    struct Label *label = NULL, *oldest = &sLabels[0];
    LabelSpec s;

    memset(&s, 0, sizeof(s));
    for (int i = 0; i < (int)sizeof(s.text); i++)
        s.text[i] = EOS;
    for (int i = 0; i < (int)sizeof(s.text) - 1 && !TextEnds(text, i); i++)
        s.text[i] = text[i];
    s.font = font;
    s.k = k;
    s.ink = ink;
    s.outline = outline;
    s.hasShadow = shadow != NULL;
    s.shadow = shadow != NULL ? *shadow : outline;
    for (int i = 0; i < LABELS && label == NULL; i++)
    {
        if (sLabels[i].pixels != NULL && memcmp(&sLabels[i].spec, &s, sizeof(s)) == 0)
            label = &sLabels[i];
        else if (sLabels[i].used < oldest->used)
            oldest = &sLabels[i];
    }
    if (label == NULL)
    {
        if (!MayBuild())
            return;
        label = oldest;
        label->spec = s;
        if (!MakeLabel(label))
            return;
    }
    label->used = ++sLabelClock;
    if (!Drawing())
        return;
    x -= k;
    y -= k;
    for (int i = 0; i < label->w; i++)
        for (int j = 0; j < label->h; j++)
        {
            const u8 *p = label->pixels + (j * label->w + i) * 4;

            if (p[0] != 0 && !Clipped(x + i, y + j))
                Over(x + i, y + j, p[0], p[1], p[2], p[3]);
        }
}

static int LabelWidth(const u8 *text, int font, int k)
{
    return (Width(text, font) - 1) * k / 4;
}

static void LabelMiddle(const u8 *text, int cx, int y, int font, int k, Rgb ink, Rgb outline, const Rgb *shadow)
{
    Label(text, cx - LabelWidth(text, font, k) / 2, y, font, k, ink, outline, shadow);
}

/* ── Plates and pictures ──────────────────────────────────────────────────── */

static int BattlePlate(int art, int x, int y, int w, int h, Rgb color, int state, int cream, int slope, int head)
{
    PlateSpec s;

    memset(&s, 0, sizeof(s));
    s.w = w;
    s.h = h;
    s.cut = art == PLATE_ART_FIGHT ? 27 : 7;
    s.cream = cream;
    s.slope = slope;
    s.head = head;
    s.state = state;
    s.art = art;
    s.ring = state == PLATE_STATE_FOCUS ? 1 + sNow.battle.blink : 0;
    s.base = color;
    return DrawPlate(x, y, &s);
}

enum { ART_BAG = 48, ART_RUN, ART_STEPS, ART_BLOCK, ART_BALL = 56 /* + BALL_ */ };
enum { BALL_OK, BALL_STATUS, BALL_FAINTED, BALL_NONE };

/* An element of Emerald 3DS's, in a plate's colour, from its anchor. */
static void BattleArt(int id, int x, int y, Rgb color)
{
    const u8 *at = sBattleArt;

    for (;;)
    {
        const s16 *head = (const s16 *)at;
        int w = head[3], h = head[4], area = w * h;

        if (head[0] == 0)
            return;
        if (head[0] == id && Drawing())
        {
            const u8 *alpha = at + 12, *tint = alpha + area, *add = tint + area;

            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++)
                {
                    int q = j * w + i, px = x + head[1] + i, py = y + head[2] + j;
                    Rgb c = RgbOf(add[q * 2] | add[q * 2 + 1] << 8);

                    if (!Clipped(px, py))
                        Over(px, py, alpha[q], Div255(color.r * tint[q]) + c.r, Div255(color.g * tint[q]) + c.g,
                             Div255(color.b * tint[q]) + c.b);
                }
            return;
        }
        at += (12 + area * 4 + 3) & ~3;
    }
}

/* FIGHT's watermark: Charizard, from its own picture, as a smooth silhouette
 * 1.1 times its size, with its darkest pixels as a second mask. */
#define MARK_SIZE 70
static u8 sMarkBody[MARK_SIZE * MARK_SIZE], sMarkLines[MARK_SIZE * MARK_SIZE];
static bool sMarkMade;

static float MarkSample(const float *m, float u, float v)
{
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float fx = u - x0, fy = v - y0, sum = 0;

    for (int dy = 0; dy < 2; dy++)
        for (int dx = 0; dx < 2; dx++)
            if (x0 + dx >= 0 && y0 + dy >= 0 && x0 + dx < 64 && y0 + dy < 64)
                sum += (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * m[(y0 + dy) * 64 + x0 + dx];
    return sum;
}

static void MakeMark(void)
{
    static u32 tiles[64 * 64 / 8], palette[16 / 2];
    static float body[64 * 64], lines[64 * 64], soft[64 * 64];

    if (!Unpack(gMonFrontPicTable[SPECIES_CHARIZARD].data, tiles, sizeof(tiles))
     || !Unpack(gMonPaletteTable[SPECIES_CHARIZARD].data, palette, sizeof(palette)))
        return;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
        {
            int at = ((y >> 3) * 8 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1);
            int value = (((const u8 *)tiles)[at] >> ((x & 1) * 4)) & 15;
            u16 c = ((const u16 *)palette)[value];

            body[y * 64 + x] = value != 0;
            lines[y * 64 + x] = value != 0 && ((c & 31) + ((c >> 5) & 31) + ((c >> 10) & 31)) * 255 / 31 < 200;
        }
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
        {
            float sum = 0;

            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                    if (x + dx >= 0 && y + dy >= 0 && x + dx < 64 && y + dy < 64)
                        sum += (dx ? 1 : 2) * (dy ? 1 : 2) * body[(y + dy) * 64 + x + dx];
            soft[y * 64 + x] = sum / 16;
        }
    for (int y = 0; y < MARK_SIZE; y++)
        for (int x = 0; x < MARK_SIZE; x++)
        {
            int inBody = 0, inLines = 0;

            for (int s = 0; s < 16; s++)
            {
                float u = (x + ((s & 3) + 0.5f) / 4) * (64.0f / 70.4f) - 0.5f;
                float v = (y + ((s >> 2) + 0.5f) / 4) * (64.0f / 70.4f) - 0.5f;

                inBody += MarkSample(soft, u, v) >= 0.47f;
                inLines += MarkSample(lines, u, v) >= 0.43f;
            }
            sMarkBody[y * MARK_SIZE + x] = inBody * 255 / 16;
            sMarkLines[y * MARK_SIZE + x] = inLines * 255 / 16;
        }
}

static void DrawMark(int x, int y, int top, int bottom)
{
    Rgb body = Shade(sHueFight, 82), lines = Shade(sHueFight, 66);

    if (!sMarkMade)
    {
        if (!MayBuild())
            return;
        sMarkMade = true;
        MakeMark();
    }
    if (!Drawing())
        return;
    for (int j = 0; j < MARK_SIZE; j++)
        for (int i = 0; i < MARK_SIZE; i++)
        {
            int a = Div255(sMarkBody[j * MARK_SIZE + i] * 217), b = Div255(sMarkLines[j * MARK_SIZE + i] * 153);

            if (y + j < top || y + j >= bottom || Clipped(x + i, y + j))
                continue;
            if (a != 0)
                Over(x + i, y + j, a, Div255(body.r * a), Div255(body.g * a), Div255(body.b * a));
            if (b != 0)
                Over(x + i, y + j, b, Div255(lines.r * b), Div255(lines.g * b), Div255(lines.b * b));
        }
}

/* Where each type's sign is on the game's sheet, in tiles (list_menu.c). */
static const u8 sTypeSigns[NUMBER_OF_MON_TYPES] = {
    [TYPE_NORMAL] = 0x20, [TYPE_FIGHTING] = 0x64, [TYPE_FLYING] = 0x60, [TYPE_POISON] = 0x80, [TYPE_GROUND] = 0x48,
    [TYPE_ROCK] = 0x44, [TYPE_BUG] = 0x6C, [TYPE_GHOST] = 0x68, [TYPE_STEEL] = 0x88, [TYPE_MYSTERY] = 0xA4,
    [TYPE_FIRE] = 0x24, [TYPE_WATER] = 0x28, [TYPE_GRASS] = 0x2C, [TYPE_ELECTRIC] = 0x40, [TYPE_PSYCHIC] = 0x84,
    [TYPE_ICE] = 0x4C, [TYPE_DRAGON] = 0xA0, [TYPE_DARK] = 0x8C,
};

static void TypeSign(int type, int x, int y)
{
    for (int j = 0; j < 12; j++)
        for (int i = 0; i < 32; i++)
        {
            int tile = sTypeSigns[type] + (j >> 3) * 16 + (i >> 3);
            int value = (gMenuInfoElements_Gfx[tile * 32 + (j & 7) * 4 + ((i & 7) >> 1)] >> ((i & 1) * 4)) & 15;

            if (value != 0)
                Put(x + i, y + j, FromGba(gMenuInfoElements2_Pal[value]));
        }
}

/* Each type's colour, as its place in the signs' palette. Some signs have two. */
static Rgb TypeColor(int type)
{
    static const u8 places[NUMBER_OF_MON_TYPES] = {
        [TYPE_NORMAL] = 9, [TYPE_FIGHTING] = 1, [TYPE_FLYING] = 6, [TYPE_POISON] = 8, [TYPE_GROUND] = 11,
        [TYPE_ROCK] = 11, [TYPE_BUG] = 4, [TYPE_GHOST] = 8, [TYPE_STEEL] = 13, [TYPE_MYSTERY] = 13,
        [TYPE_FIRE] = 2, [TYPE_WATER] = 7, [TYPE_GRASS] = 5, [TYPE_ELECTRIC] = 3, [TYPE_PSYCHIC] = 12,
        [TYPE_ICE] = 6, [TYPE_DRAGON] = 7, [TYPE_DARK] = 14,
    };

    return type < NUMBER_OF_MON_TYPES ? RgbOf(FromGba(gMenuInfoElements2_Pal[places[type]])) : sHueEmpty;
}

/* ── The menus ────────────────────────────────────────────────────────────── */

#define ACT_Y  32
#define ACT_H  74
#define ROW_Y  138
#define ROW_W  100
#define ROW_PH 72
#define ROW_X(i) (6 + 104 * (i))
#define BALL_X 236
#define BALL_W 78
#define MOVE_W 150
#define MOVE_H 80
#define MOVE_X(i) ((i) & 1 ? 164 : 6)
#define MOVE_Y(i) ((i) & 2 ? 106 : 20)
#define BACK_X 84
#define BACK_Y 192
#define BACK_W 152
#define BACK_H 26
#define ANSWER_Y 84

static int PlateStateOf(int spot, bool focused)
{
    return sNow.pressed == spot ? PLATE_STATE_PRESSED : focused ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL;
}

static void DrawBack(void)
{
    int oy = BattlePlate(PLATE_ART_PLAIN, BACK_X, BACK_Y, BACK_W, BACK_H, sHueCancel, PlateStateOf(SPOT_BACK, false), 0, 50, 0);

    LabelMiddle(Ascii("CANCEL"), SCREEN_W / 2, oy + 6, FONT_NORMAL, 4, sPureWhite, PLATE_DARK(sHueCancel), NULL);
}

static void DrawFight(void)
{
    const struct BattleShown *b = &sNow.battle;
    bool wide = b->ball != ITEM_NONE;
    int x = wide ? 6 : 18, w = wide ? 224 : 284;
    int state = PlateStateOf(SPOT_ACTION, b->cursor == 0);
    int oy = BattlePlate(PLATE_ART_FIGHT, x, ACT_Y, w, ACT_H, sHueFight, state, 60, 50, 0);
    Rgb dark = PLATE_DARK(sHueFight), shadow = PLATE_SHADOW(sHueFight);

    DrawMark(x + w - 84, oy - 1, oy + 3, ACT_Y + ACT_H - 3);
    if (b->safari)
    {
        DrawItem(ITEM_SAFARI_BALL, x + w / 2 - 22, oy + ACT_H / 2 - 3, 1, false);
        Label(Ascii("BALL"), x + w / 2 - 4, oy + ACT_H / 2 - 16, FONT_NORMAL, 8, sCream, dark, &shadow);
        Label(Number("*%u", b->safariBalls, 0), x + w / 2 + 52, oy + ACT_H / 2 + 4, FONT_SMALL, 4, sPureWhite, dark, NULL);
    }
    else
        LabelMiddle(Ascii("FIGHT"), x + (60 + w - 64) / 2, oy + ACT_H / 2 - 18, FONT_NORMAL, 10, sCream, dark, &shadow);
}

/* The ball that is thrown without opening the bag. */
static void DrawQuickBall(void)
{
    const struct BattleShown *b = &sNow.battle;
    bool pressed = sNow.pressed >= SPOT_BALL && sNow.pressed <= SPOT_BALL_NEXT;
    int oy = BattlePlate(PLATE_ART_BALL, BALL_X, ACT_Y, BALL_W, ACT_H, sHueBall,
                         pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL, 34, 50, 0);
    Rgb dark = PLATE_DARK(sHueBall), shadow = PLATE_SHADOW(sHueBall);
    u8 name[48];

    CopyItemName(b->ball, name);
    DrawItem(b->ball, BALL_X + 38, oy + ACT_H / 2 - 1, 1, false);
    LabelMiddle(name, BALL_X + BALL_W / 2, oy + 6, FONT_SMALL, 4, sPureWhite, dark, NULL);
    LabelMiddle(Number("*%u", b->ballCount, 0), BALL_X + BALL_W / 2, oy + ACT_H - 17, FONT_NORMAL, 4, sCream, dark, &shadow);
    for (int row = 0; b->ballKinds > 1 && row < 13; row++)
        for (int i = 0; i < (row < 6 ? row : 12 - row) + 2; i++)
        {
            int half = (row < 6 ? row : 12 - row) + 1, y = oy + ACT_H / 2 - 6 + row;

            if (Drawing())
            {
                Over(BALL_X + 11 - half + i, y, 96, 0, 0, 0);
                Over(BALL_X + BALL_W - 12 + i, y, 96, 0, 0, 0);
            }
        }
}

static void DrawActions(void)
{
    static const char *const names[2][3] = { { "BAG", "POK~MON", "RUN" }, { "BAIT", "ROCK", "RUN" } };
    const struct BattleShown *b = &sNow.battle;
    const Rgb hues[3] = { sHueBag, sHueMon, sHueRun };

    DrawFight();
    if (b->ball != ITEM_NONE)
        DrawQuickBall();
    for (int i = 0; i < 3; i++)
    {
        int x = ROW_X(i), oy = BattlePlate(PLATE_ART_PLAIN, x, ROW_Y, ROW_W, ROW_PH, hues[i],
                                           PlateStateOf(SPOT_ACTION + 1 + i, b->cursor == 1 + i), 24, 36, 0);

        if (i == 2)
            BattleArt(ART_RUN, x, oy, hues[i]);
        else if (b->safari && i == 0)
            DrawItem(ITEM_ORAN_BERRY, x + ROW_W - 28, oy + 26, 1, false);
        else if (b->safari)
            BattleArt(ART_BLOCK, x, oy, hues[i]);
        else if (i == 0)
            BattleArt(ART_BAG, x, oy, hues[i]);
        else
            for (int n = 0; n < PARTY_SIZE; n++)
                BattleArt(ART_BALL + b->party[n], x + ROW_W - 82 + n * 14, oy + 18, hues[i]);
        Label(Ascii(names[b->safari][i]), x + 9, oy + ROW_PH - 27, FONT_NORMAL, 6, PLATE_DARK(hues[i]), sCream, NULL);
    }
}

static void DrawMoves(void)
{
    static const Style low = STYLE(200, 160, 16, 248, 232, 152, FALSE), lower = STYLE(224, 112, 32, 248, 200, 152, FALSE),
                       none = STYLE(224, 8, 8, 248, 184, 112, FALSE);
    const struct BattleShown *b = &sNow.battle;

    for (int i = 0; i < MAX_MON_MOVES; i++)
    {
        int move = b->moves[i], x = MOVE_X(i), y = MOVE_Y(i), oy;
        const struct BattleMove *data = &gBattleMoves[move];
        const Style *style = &sInk;
        Rgb color, dark, shadow;
        u8 number[16];

        if (move == MOVE_NONE || move >= MOVES_COUNT)
        {
            BattlePlate(PLATE_ART_PLAIN, x, y, MOVE_W, MOVE_H, sHueEmpty, PLATE_STATE_NORMAL, 0, 50, 24);
            continue;
        }
        color = TypeColor(data->type);
        dark = PLATE_DARK(color);
        shadow = PLATE_SHADOW(color);
        oy = BattlePlate(PLATE_ART_PLAIN, x, y, MOVE_W, MOVE_H, color, PlateStateOf(SPOT_MOVE + i, b->cursor == i), 0, 50, 24);
        Label(gMoveNames[move], x + 10, oy + 6, FONT_NORMAL, 4, sPureWhite, dark, &shadow);
        if (!Drawing())
            continue;
        TypeSign(data->type, x + 11, oy + 34);
        if (b->pp[i] == 0)
            style = &none;
        else if (b->pp[i] <= b->maxPp[i] / 4)
            style = &lower;
        else if (b->pp[i] <= b->maxPp[i] / 2)
            style = &low;
        TextRight(x + MOVE_W - 12, oy + 33, Number("PP %u/%u", b->pp[i], b->maxPp[i]), FONT_NORMAL, style);
        StringCopy(number, data->power > 1 ? Number("POW %u", data->power, 0) : Ascii("POW ---"));
        Text(x + 12, oy + 56, number, FONT_SMALL, &sInk);
        TextRight(x + MOVE_W - 12, oy + 56, data->accuracy != 0 ? Number("ACC %u", data->accuracy, 0) : Ascii("ACC ---"),
                  FONT_SMALL, &sInk);
        if (Port_Extra(EXTRA_MOVE_SPLIT))
        {
            static const char *const categories[] = { "PHYS", "SPEC", "STATUS" };

            TextIn(Ascii(categories[Port_MoveCategory(move, data->type)]), x + 44, oy + 53, MOVE_W - 88, 16, FONT_SMALL, 'c', &sGreen, 0);
        }
    }
    DrawBack();
}

/* The battlers as they stand on the top screen: the opponents above (their
 * right one is on the left), the player's side below. One that the move cannot
 * reach is grey. */
static const u8 sTargetPlaces[MAX_BATTLERS_COUNT] = {
    B_POSITION_OPPONENT_RIGHT, B_POSITION_OPPONENT_LEFT, B_POSITION_PLAYER_LEFT, B_POSITION_PLAYER_RIGHT,
};

static void DrawTargets(void)
{
    const struct BattleShown *b = &sNow.battle;

    for (int i = 0; i < MAX_BATTLERS_COUNT; i++)
    {
        const struct TargetShown *t = &b->targets[i];
        Rgb color = !t->live ? sHueEmpty : i < 2 ? sHueFight : sHueRun, dark = PLATE_DARK(color), shadow = PLATE_SHADOW(color);
        int x = MOVE_X(i), y = MOVE_Y(i), oy, end;

        if (t->species == SPECIES_NONE)
            continue;
        oy = BattlePlate(PLATE_ART_PLAIN, x, y, MOVE_W, MOVE_H, color,
                         t->live ? PlateStateOf(SPOT_TARGET + i, b->cursor == i) : PLATE_STATE_NORMAL, 0, 50, 24);
        LabelMiddle(t->name, x + MOVE_W / 2, oy + 6, FONT_NORMAL, 4, sPureWhite, dark, &shadow);
        DrawIcon(GetMonIconPtr(t->species, t->personality, 0), 4, gMonIconPalettes[gMonIconPaletteIndices[t->species]],
                 x + 26, oy + 50, !t->live);
        end = Text(x + 50, oy + 32, Number("Lv%u", t->level, 0), FONT_SMALL, t->live ? &sInk : &sGrey);
        if (t->gender != MON_GENDERLESS)
        {
            u8 sign[2] = { t->gender == MON_MALE ? CHAR_MALE : CHAR_FEMALE, EOS };

            Text(end + 4, oy + 32, sign, FONT_SMALL, !t->live ? &sGrey : t->gender == MON_MALE ? &sMale : &sFemale);
        }
        HpBar(x + 50, oy + 48, 90, t->hp, t->maxHp);
        if (i >= 2)
            TextRight(x + MOVE_W - 10, oy + 56, Number("%u/%u", t->hp, t->maxHp), FONT_SMALL, t->live ? &sInk : &sGrey);
    }
    DrawBack();
}

static void DrawAnswers(void)
{
    static const char *const names[2] = { "YES", "NO" };

    for (int i = 0; i < 2; i++)
    {
        Rgb color = i == 0 ? sHueMon : sHueFight, dark = PLATE_DARK(color), shadow = PLATE_SHADOW(color);
        int oy = BattlePlate(PLATE_ART_PLAIN, MOVE_X(i), ANSWER_Y, MOVE_W, ROW_PH, color,
                             PlateStateOf(SPOT_ANSWER + i, sNow.battle.cursor == i), 24, 36, 0);

        LabelMiddle(Ascii(names[i]), MOVE_X(i) + MOVE_W / 2 + 6, oy + ROW_PH / 2 - 14, FONT_NORMAL, 8, sCream, dark, &shadow);
    }
}

static void DrawBattleMenu(void)
{
    switch (sNow.battle.ask)
    {
    case ASK_ACTION: DrawActions(); break;
    case ASK_MOVE:   DrawMoves();   break;
    case ASK_TARGET: DrawTargets(); break;
    case ASK_YES_NO: DrawAnswers(); break;
    }
}

static void DrawBattle(void)
{
    memcpy(sCanvas, sBattleBackdrop, sizeof(sCanvas));
    if (sNow.window)
    {
        Frame(WINDOW_X - 2, BATTLE_WINDOW_Y - 2, CTR_GBA_WIDTH + 4, CTR_GBA_HEIGHT + 4);
        DrawBack();
    }
    else
        DrawBattleMenu();
}

static int BattleSpotAt(int x, int y)
{
    const struct BattleShown *b = &sNow.battle;

    if (sNow.window || b->ask == ASK_MOVE || b->ask == ASK_TARGET)
        if (Inside(x, y, BACK_X - 4, BACK_Y - 4, BACK_W + 8, SCREEN_H - BACK_Y + 4))
            return SPOT_BACK;
    if (sNow.window)
        return SPOT_NONE;
    switch (b->ask)
    {
    case ASK_ACTION:
        if (b->ball != ITEM_NONE && Inside(x, y, BALL_X, ACT_Y, BALL_W, ACT_H))
        {
            if (b->ballKinds > 1 && x < BALL_X + 18)
                return SPOT_BALL_BACK;
            return b->ballKinds > 1 && x >= BALL_X + BALL_W - 18 ? SPOT_BALL_NEXT : SPOT_BALL;
        }
        if (b->ball != ITEM_NONE ? Inside(x, y, 6, ACT_Y, 224, ACT_H) : Inside(x, y, 18, ACT_Y, 284, ACT_H))
            return SPOT_ACTION;
        for (int i = 0; i < 3; i++)
            if (Inside(x, y, ROW_X(i), ROW_Y, ROW_W, ROW_PH))
                return SPOT_ACTION + 1 + i;
        break;
    case ASK_MOVE:
    case ASK_TARGET:
        for (int i = 0; i < 4; i++)
            if (Inside(x, y, MOVE_X(i), MOVE_Y(i), MOVE_W, MOVE_H))
            {
                if (b->ask == ASK_MOVE)
                    return b->moves[i] != MOVE_NONE ? SPOT_MOVE + i : SPOT_NONE;
                return b->targets[i].species != SPECIES_NONE && b->targets[i].live ? SPOT_TARGET + i : SPOT_NONE;
            }
        break;
    case ASK_YES_NO:
        for (int i = 0; i < 2; i++)
            if (Inside(x, y, MOVE_X(i), ANSWER_Y, MOVE_W, ROW_PH))
                return SPOT_ANSWER + i;
        break;
    }
    return SPOT_NONE;
}

/* ── What the game asks, and what was tapped ──────────────────────────────── */

static struct
{
    int kind, battler, tap;
    u32 at, tapAt;      /* steps */
    bool screen;        /* a tap chose BAG or POKeMON */
    u16 thrown;         /* ... or a ball */
} sAsk;
static u16 sQuickBall;  /* the one last thrown or turned to */

/* Once each step while the game waits: the tap since the last one. */
static int TakeBattleTap(int kind)
{
    int tap = sAsk.kind == kind && sStep - sAsk.tapAt < 4 ? sAsk.tap : SPOT_NONE;

    sAsk.kind = kind;
    sAsk.battler = gActiveBattler;
    sAsk.at = sStep;
    sAsk.tap = SPOT_NONE;
    return tap;
}

static void PressForGame(u16 button)
{
    gMain.newKeys = (gMain.newKeys & ~(A_BUTTON | B_BUTTON | DPAD_ANY | START_BUTTON | SELECT_BUTTON)) | button;
}

/* A ball can be thrown: a wild Pokemon, and room for it. */
static bool CanThrowBall(void)
{
    return !(gBattleTypeFlags & (BATTLE_TYPE_TRAINER | BATTLE_TYPE_LINK | BATTLE_TYPE_SAFARI | BATTLE_TYPE_DOUBLE
                                 | BATTLE_TYPE_FIRST_BATTLE | BATTLE_TYPE_OLD_MAN_TUTORIAL | BATTLE_TYPE_POKEDUDE | BATTLE_TYPE_GHOST))
        && !IsPlayerPartyAndPokemonStorageFull();
}

/* The balls in the bag, and the one after or before the chosen one. */
static int FindBall(int by)
{
    const struct BagPocket *pocket = &gBagPockets[POCKET_POKE_BALLS - 1];
    int count = 0, chosen = 0;

    while (count < pocket->capacity && BagGetItemIdByPocketPosition(POCKET_POKE_BALLS, count) != ITEM_NONE)
    {
        if (BagGetItemIdByPocketPosition(POCKET_POKE_BALLS, count) == sQuickBall)
            chosen = count;
        count++;
    }
    sQuickBall = count == 0 ? ITEM_NONE : BagGetItemIdByPocketPosition(POCKET_POKE_BALLS, (chosen + count + by) % count);
    return count;
}

void Port_BattleAction(void)
{
    int tap = TakeBattleTap(ASK_ACTION), choice;
    u8 *cursor = &gActionSelectionCursor[gActiveBattler];

    sAsk.screen = false;
    sAsk.thrown = ITEM_NONE;
    if (tap >= SPOT_ACTION && tap < SPOT_ACTION + 4)
        choice = tap - SPOT_ACTION;
    else if (tap == SPOT_BALL && CanThrowBall() && FindBall(0) > 0)
    {
        choice = 1;
        sAsk.thrown = sQuickBall;
    }
    else
        return;
    if (choice != *cursor)
    {
        ActionSelectionDestroyCursorAt(*cursor);
        *cursor = choice;
        ActionSelectionCreateCursorAt(*cursor, 0);
    }
    sAsk.screen = (choice == 1 || choice == 2) && sAsk.thrown == ITEM_NONE && !(gBattleTypeFlags & BATTLE_TYPE_SAFARI);
    PressForGame(A_BUTTON);
}

bool8 Port_BattleMove(void)
{
    const struct ChooseMoveStruct *info = (const struct ChooseMoveStruct *)&gBattleBufferA[gActiveBattler][4];
    int tap = TakeBattleTap(ASK_MOVE);
    u8 *cursor = &gMoveSelectionCursor[gActiveBattler];

    if (tap == SPOT_BACK)
        PressForGame(B_BUTTON);
    if (tap < SPOT_MOVE || tap >= SPOT_MOVE + MAX_MON_MOVES || info->moves[tap - SPOT_MOVE] == MOVE_NONE)
        return FALSE;
    PressForGame(A_BUTTON);
    if (tap - SPOT_MOVE == *cursor)
        return FALSE;
    MoveSelectionDestroyCursorAt(*cursor);
    *cursor = tap - SPOT_MOVE;
    MoveSelectionCreateCursorAt(*cursor, 0);
    return TRUE;
}

/* The test in HandleInputChooseTarget: someone is there, and not the user
 * itself unless its move may be aimed at the user. */
static bool TargetLive(int battler, int user)
{
    int move;

    if (battler >= gBattlersCount || (gAbsentBattlerFlags & gBitTable[battler]))
        return false;
    if (GetBattlerSide(battler) == B_SIDE_OPPONENT || battler != user)
        return true;
    move = GetMonData(&gPlayerParty[gBattlerPartyIndexes[user]], MON_DATA_MOVE1 + gMoveSelectionCursor[user]);
    return (gBattleMoves[move].target & MOVE_TARGET_USER_OR_SELECTED) != 0;
}

void Port_BattleTarget(void)
{
    int tap = TakeBattleTap(ASK_TARGET), battler;

    if (tap == SPOT_BACK)
        PressForGame(B_BUTTON);
    if (tap < SPOT_TARGET || tap >= SPOT_TARGET + MAX_BATTLERS_COUNT)
        return;
    battler = GetBattlerAtPosition(sTargetPlaces[tap - SPOT_TARGET]);
    if (!TargetLive(battler, gActiveBattler))
        return;
    if (battler != gMultiUsePlayerCursor)
    {
        gSprites[gBattlerSpriteIds[gMultiUsePlayerCursor]].callback = SpriteCB_HideAsMoveTarget;
        EndBounceEffect(gMultiUsePlayerCursor, BOUNCE_HEALTHBOX);
        gMultiUsePlayerCursor = battler;
        gSprites[gBattlerSpriteIds[battler]].callback = SpriteCB_ShowAsMoveTarget;
    }
    PressForGame(A_BUTTON);
}

void Port_BattleYesNo(void)
{
    int tap = TakeBattleTap(ASK_YES_NO);

    if (tap == SPOT_ANSWER)
    {
        gBattleCommunication[CURSOR_POSITION] = 0;
        PressForGame(A_BUTTON);
    }
    else if (tap == SPOT_ANSWER + 1)
        PressForGame(B_BUTTON);
}

u16 Port_TakeThrownBall(void)
{
    u16 ball = sAsk.thrown;

    sAsk.thrown = ITEM_NONE;
    if (ball != ITEM_NONE && !RemoveBagItem(ball, 1))
        ball = ITEM_NONE;
    return ball;
}

/* A tap on one of the battle's plates. */
static void TapBattle(int spot)
{
    if (spot == SPOT_BACK && sNow.window)
        sBackUntil = sStep + 4;
    else if (spot == SPOT_BALL_BACK || spot == SPOT_BALL_NEXT)
    {
        FindBall(spot == SPOT_BALL_BACK ? -1 : 1);
        sNow.battle.ball = sQuickBall;
        sNow.battle.ballCount = BagGetQuantityByItemId(sQuickBall);
        PlaySE(SE_SELECT);
    }
    else
    {
        sAsk.tap = spot;
        sAsk.tapAt = sStep;
    }
}

static void GatherPartyBalls(void)
{
    int n = 0;

    for (int i = 0; i < PARTY_SIZE; i++)
    {
        int species = GetMonData(&gPlayerParty[i], MON_DATA_SPECIES_OR_EGG);

        if (species != SPECIES_NONE && species != SPECIES_EGG)
            sNow.battle.party[n++] = GetMonData(&gPlayerParty[i], MON_DATA_HP) == 0 ? BALL_FAINTED
                                   : GetMonData(&gPlayerParty[i], MON_DATA_STATUS) != 0 ? BALL_STATUS : BALL_OK;
    }
    while (n < PARTY_SIZE)
        sNow.battle.party[n++] = BALL_NONE;
}

static void GatherTargets(void)
{
    memset(sNow.battle.targets, 0, sizeof(sNow.battle.targets));
    for (int i = 0; i < MAX_BATTLERS_COUNT; i++)
    {
        struct TargetShown *t = &sNow.battle.targets[i];
        int battler = GetBattlerAtPosition(sTargetPlaces[i]);
        const struct BattlePokemon *mon = &gBattleMons[battler];

        if (battler >= gBattlersCount || (gAbsentBattlerFlags & gBitTable[battler]) || mon->species == SPECIES_NONE)
            continue;
        t->species = mon->species;
        t->personality = mon->personality;
        t->hp = mon->hp;
        t->maxHp = mon->maxHP;
        t->level = mon->level;
        t->gender = GetGenderFromSpeciesAndPersonality(mon->species, mon->personality);
        t->live = TargetLive(battler, sAsk.battler);
        CopyName(t->name, mon->nickname, sizeof(t->name));
    }
}

/* Every step. The values that take time, when a menu opens. */
static void GatherBattle(void)
{
    struct BattleShown *b = &sNow.battle;
    int before = b->ask, battler = b->battler;

    if (!gMain.inBattle)
    {
        if (b->on)
            memset(b, 0, sizeof(*b));
        return;
    }
    b->on = TRUE;
    b->ask = sStep - sAsk.at <= 2 ? sAsk.kind : ASK_NONE;
    b->cursor = b->blink = 0;
    if (b->ask == ASK_NONE)
        return;
    b->battler = sAsk.battler;
    b->blink = (sStep / 16) & 1;
    if (b->ask == ASK_ACTION)
    {
        b->cursor = gActionSelectionCursor[b->battler];
        if (before == ASK_ACTION && battler == b->battler)
            return;
        b->safari = (gBattleTypeFlags & BATTLE_TYPE_SAFARI) != 0;
        b->safariBalls = gNumSafariBalls;
        b->ballKinds = CanThrowBall() ? FindBall(0) : 0;
        b->ball = b->ballKinds > 0 ? sQuickBall : ITEM_NONE;
        b->ballCount = b->ball != ITEM_NONE ? BagGetQuantityByItemId(b->ball) : 0;
        GatherPartyBalls();
    }
    else if (b->ask == ASK_MOVE)
    {
        const struct ChooseMoveStruct *info = (const struct ChooseMoveStruct *)&gBattleBufferA[b->battler][4];

        b->cursor = gMoveSelectionCursor[b->battler];
        memcpy(b->moves, info->moves, sizeof(b->moves));
        memcpy(b->pp, info->currentPp, sizeof(b->pp));
        memcpy(b->maxPp, info->maxPp, sizeof(b->maxPp));
    }
    else if (b->ask == ASK_TARGET)
    {
        for (int i = 0; i < MAX_BATTLERS_COUNT; i++)
            if (sTargetPlaces[i] == GetBattlerPosition(gMultiUsePlayerCursor))
                b->cursor = i;
        if (before != ASK_TARGET)
            GatherTargets();
    }
    else
        b->cursor = gBattleCommunication[CURSOR_POSITION] != 0;
}

/*
 * While the turn plays out the next menus are made ready, one plate or label a
 * step: they are drawn in all their looks with nothing let through, so only
 * what is missing is made. When they come they are only copied.
 */
static void WarmBattle(void)
{
    static bool done;
    static int made;
    struct BattleShown saved = sNow.battle;
    const struct BattlePokemon *mon = &gBattleMons[GetBattlerAtPosition(B_POSITION_PLAYER_LEFT)];
    u8 pressed = sNow.pressed;

    if (saved.ask != ASK_NONE || sNow.window)
    {
        done = false;
        made = 0;
        return;
    }
    if (done || gBattlersCount == 0 || mon->species == SPECIES_NONE)
        return;
    sBuilds = 1;
    ClipTo(0, 0, 0, 0);
    sNow.pressed = SPOT_NONE;
    sNow.battle.safari = (gBattleTypeFlags & BATTLE_TYPE_SAFARI) != 0;
    if (made == 0)
    {
        saved.ballKinds = CanThrowBall() ? FindBall(0) : 0;
        saved.ball = saved.ballKinds > 0 ? sQuickBall : ITEM_NONE;
        saved.ballCount = saved.ball != ITEM_NONE ? BagGetQuantityByItemId(saved.ball) : 0;
    }
    sNow.battle.ball = saved.ball;
    sNow.battle.ballKinds = saved.ballKinds;
    sNow.battle.ballCount = saved.ballCount;
    memcpy(sNow.battle.moves, mon->moves, sizeof(sNow.battle.moves));
    for (int look = 0; look < 16 && sBuilds > 0; look++)
    {
        sNow.battle.ask = look < 8 ? ASK_ACTION : ASK_MOVE;
        sNow.battle.cursor = (look >> 1) & 3;
        sNow.battle.blink = look & 1;
        DrawBattleMenu();
    }
    /* More than fit would go on for ever. */
    done = sBuilds > 0 || ++made > 80;
    sBuilds = -1;
    ClipOff();
    sNow.pressed = pressed;
    sNow.battle = saved;
}
