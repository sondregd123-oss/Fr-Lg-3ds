/*
 * The touch menu's plates (included by 3ds_bottom.c): how Emerald 3DS draws
 * its bottom screen's buttons and panels.
 *
 * Adapted from Emerald 3DS's 3ds_port/src/3ds_bottom_plate.inc (Zallax and
 * contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 * RenderPlateRows and what it uses, the packing and the blending are theirs.
 * Changes: a small cache in place of theirs (no pictures made ahead of time and
 * none kept on the SD card), this port's clip, and the battle menus' plates,
 * with the measures of their scripts/gen_battle_art.py.
 *
 * A plate is a soft shadow, an ink outline with its corners cut, a face shaded
 * top to bottom, a gloss over its top half, a light rim and faint scanlines.
 * It may have a cream end on the left. Pressed, it sinks and goes darker. Each
 * is made once and kept: for each pixel what is left of what lies under it (t)
 * and what is added over that (c).
 */

#define PLATE_SINK 2
/* Room round a plate for its ring and shadow: left, top, right, bottom. */
#define PLATE_ML 6
#define PLATE_MT 6
#define PLATE_MR 6
#define PLATE_MB 8

enum { PLATE_STATE_NORMAL, PLATE_STATE_FOCUS, PLATE_STATE_PRESSED };
enum { PLATE_ART_PLAIN, PLATE_ART_FIGHT, PLATE_ART_BALL };

typedef struct
{
    s16 w, h;
    s16 cream;          /* width of the cream end on the left, 0 for none */
    u8 cut;             /* the corners' cut */
    u8 slope;           /* the cream end's slant, in hundredths */
    u8 head;            /* rows of coloured top over a light face, 0 for none */
    u8 state;           /* PLATE_STATE_* */
    u8 art;             /* PLATE_ART_*: the faint ball on the cream end */
    u8 ring;            /* the ring's colour when it has the focus */
    Rgb base;
} PlateSpec;

static const Rgb sPlateInk = {22, 28, 38};
/* The menu's, and the two that the battle's blinks between. */
static const Rgb sPlateRings[] = {{248, 104, 48}, {255, 120, 40}, {255, 206, 72}};

/* The normal distribution's integral, Phi(z), at z = i / 16 - 4. */
#define PHI_STEPS 129
static float sPhi[PHI_STEPS];

static void BuildPhi(void)
{
    for (int i = 0; i < PHI_STEPS; ++i)
        sPhi[i] = 0.5f * erfcf(-((float)i / 16.0f - 4.0f) / 1.41421356f);
}

/* A blurred edge's coverage at signed distance d (negative inside), blur sigma. */
static inline float Blurred(float d, float sigma)
{
    float z = -d / sigma, f;
    int i;

    if (z <= -4.0f)
        return 0.0f;
    if (z >= 4.0f)
        return 1.0f;
    f = (z + 4.0f) * 16.0f;
    i = (int)f;
    return sPhi[i] + (sPhi[i + 1] - sPhi[i]) * (f - i);
}

static inline float Clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* A pixel's coverage by a shape whose edge is at signed distance d. */
static inline float Cover(float d)
{
    return Clamp01(0.5f - d);
}

/* Distance from (u, v) to the chamfered rectangle (x, y, w, h, cut). */
static inline float ChamferDist(float u, float v, float x, float y, float w, float h, float c)
{
    float hw = w * 0.5f, hh = h * 0.5f;
    float du = fabsf(u - (x + hw)), dv = fabsf(v - (y + hh));
    float a = du - hw, b = dv - hh, k = (du + dv - (hw + hh - c)) * 0.70710678f;

    if (b > a) a = b;
    return k > a ? k : a;
}

typedef struct { float r, g, b; } Rgbf;

static inline Rgbf Mixf(Rgbf a, Rgbf b, float t)
{
    return (Rgbf){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

static inline Rgbf Fl(Rgb c)
{
    return (Rgbf){c.r, c.g, c.b};
}

/* Through colour stops (t ascending) at t. */
static Rgbf Ramp(const float *ts, const Rgbf *cs, int n, float t)
{
    if (t <= ts[0])
        return cs[0];
    for (int k = 0; k + 1 < n; ++k)
        if (t <= ts[k + 1])
            return Mixf(cs[k], cs[k + 1], (t - ts[k]) / (ts[k + 1] - ts[k] > 1e-6f ? ts[k + 1] - ts[k] : 1e-6f));
    return cs[n - 1];
}

/* One layer over the pixel so far: t what is left of the backdrop, c what is added. */
typedef struct { float t, r, g, b; } Px;

static inline void Paint(Px *p, Rgbf c, float a)
{
    if (a <= 0.0f)
        return;
    if (a > 1.0f)
        a = 1.0f;
    p->t *= 1.0f - a;
    p->r += (c.r - p->r) * a;
    p->g += (c.g - p->g) * a;
    p->b += (c.b - p->b) * a;
}

/* The faint Poké Ball's coverage at distance (dx, dy) from its centre. */
static float FaintBall(float dx, float dy, float r)
{
    float d = sqrtf(dx * dx + dy * dy);
    float ring = Cover(d - r) - Cover(d - (r - 2.5f));
    float band = Clamp01(0.5f - (fabsf(dy) - r * 0.11f)) * Cover(fabsf(dx) - r);
    float disc = Cover(d - r * 0.42f);
    float hole = Cover(d - r * 0.24f);
    float m = ring > band ? ring : band;

    if (disc > m)
        m = disc;
    return m * (1.0f - hole);
}

/*
 * The plate's picture, (w + PLATE_ML + PLATE_MR) x (h + PLATE_MT + PLATE_MB),
 * column by column, its top-left PLATE_ML, PLATE_MT out from the plate's. `oddRow`
 * says whether its first row is an odd one on screen (the scanlines). Its
 * rows [j0, j1) only: a plate made ahead is made a few rows a frame.
 */
static void RenderPlateRows(const PlateSpec *s, u8 *outT, u16 *outC, bool8 oddRow, int j0, int j1)
{
    static const Rgbf white = {255, 255, 255}, black = {0, 0, 0};
    const Rgbf base = Fl(s->base), ink = Fl(sPlateInk), ring = Fl(sPlateRings[s->ring]);
    const Rgbf creamTop = {252, 245, 234}, creamLow = {236, 224, 208}, creamBall = {222, 204, 188};
    const Rgbf shadowColour = {10, 50, 44};
    bool8 pressed = s->state == PLATE_STATE_PRESSED, focus = s->state == PLATE_STATE_FOCUS;
    int pw = s->w + PLATE_ML + PLATE_MR, ph = s->h + PLATE_MT + PLATE_MB;
    float w = s->w, h = s->h, c = s->cut, slope = s->slope / 100.0f;
    float oy = pressed ? PLATE_SINK : 0, hh = h - (pressed ? PLATE_SINK : 0);
    float shadowY = pressed ? PLATE_SINK - 0.5f : 3.5f;
    Rgbf top = Mixf(base, white, 0.22f), mid = base, low = Mixf(base, black, 0.16f), deep = Mixf(base, black, 0.30f);
    Rgbf faceStops[3] = {Mixf(base, white, 0.88f), Mixf(base, white, 0.84f), Mixf(base, white, 0.72f)};
    static const float faceTs[3] = {0, 0.6f, 1};
    static const float fadeTs[4] = {0, 0.55f, 0.8f, 1};
    static const Rgbf fadeCs[4] = {{255, 255, 255}, {90, 90, 90}, {40, 40, 40}, {170, 170, 170}};

    float ballX = 13, ballY = 16, ballR = 12, ballA = 0.85f;

    if (s->art == PLATE_ART_FIGHT)
        ballX = 31, ballY = hh / 2 - 1, ballR = 21, ballA = 0.9f;
    else if (s->art == PLATE_ART_BALL)
        ballX = 15, ballY = hh / 2, ballR = 13, ballA = 0.8f;
    if (focus)
    {
        top = Mixf(top, white, 0.15f);
        mid = Mixf(base, white, 0.12f);
    }
    if (pressed)
    {
        top = mid;
        mid = low;
        low = deep;
    }
    if (j1 > ph)
        j1 = ph;
    for (int j = j0; j < j1; ++j)
    {
        float v = j - PLATE_MT + 0.5f, tRow = (v - oy) / hh;
        float creamEdge = s->cream + (oy + hh * 0.5f - v) * slope;
        float bandEdge0 = oy + hh * 0.64f, bandSlope = -hh * 0.06f / w;
        float gloss = 0.16f * (1.0f - Clamp01((v - oy) / (hh * 0.5f)));
        float fade = Ramp(fadeTs, fadeCs, 4, tRow).r / 255.0f;
        bool8 scan = ((j & 1) != 0) == (oddRow != 0);
        static const float gradTs[3] = {0, 0.45f, 1};
        Rgbf grad[3] = {top, mid, low};
        Rgbf face = Ramp(gradTs, grad, 3, tRow);
        Rgbf cream = tRow <= 0.6f ? creamTop : Mixf(creamTop, creamLow, Clamp01((tRow - 0.6f) / 0.4f));
        Rgbf headFace = s->head ? Ramp(faceTs, faceStops, 3, (v - (oy + s->head)) / (hh - s->head)) : black;
        float headCover = s->head ? Clamp01(v + 0.5f - (oy + s->head)) : 0.0f;
        float sep = s->head ? Clamp01((v + 0.5f < oy + s->head + 0.6f ? v + 0.5f : oy + s->head + 0.6f)
                                      - (v - 0.5f > oy + s->head - 0.6f ? v - 0.5f : oy + s->head - 0.6f)) : 0.0f;

        for (int i = 0; i < pw; ++i)
        {
            float u = i - PLATE_ML + 0.5f;
            float d = ChamferDist(u, v, 0, oy, w, hh, c);
            float covI = Cover(d + 1.2f);
            Px p = {1.0f, 0, 0, 0};

            Paint(&p, shadowColour, 0.55f * Blurred(ChamferDist(u, v, 0, shadowY, w, h - (pressed ? PLATE_SINK : 0), c), 1.23f));
            if (focus)
            {
                float dr = ChamferDist(u, v, -2.5f, oy - 2.5f, w + 5, hh + 5, c + 1);

                Paint(&p, ring, 0.9f * Blurred(dr, 1.62f));
                Paint(&p, ring, Cover(dr));
            }
            if (d < 1.0f)
            {
                Paint(&p, ink, Cover(d));
                if (covI > 0.0f)
                {
                    float creamCover = s->cream ? Clamp01(creamEdge - u + 0.5f) * covI : 0.0f;

                    Paint(&p, face, covI);
                    Paint(&p, deep, 0.45f * covI * Clamp01(v + 0.5f - (bandEdge0 + bandSlope * u)));
                    if (s->cream)
                    {
                        static const float stripes[3][3] = {{1.0f, 2.0f, 0.85f}, {5, 9, 0.22f}, {17, 4, 0.14f}};

                        Paint(&p, cream, creamCover);
                        for (int k = 0; k < 3; ++k)
                        {
                            float a = creamEdge + stripes[k][0], b = a + stripes[k][1];
                            float cov = Clamp01(u + 0.5f - a) - Clamp01(u + 0.5f - b);

                            Paint(&p, white, stripes[k][2] * cov * covI);
                        }
                        Paint(&p, creamBall, ballA * creamCover * FaintBall(u - ballX, v - (oy + ballY), ballR));
                    }
                    if (s->head)
                    {
                        Paint(&p, headFace, headCover * covI);
                        Paint(&p, ink, 0.9f * sep * covI);
                        if (v < oy + s->head + 0.5f)
                        {
                            static const float stripes[2][3] = {{0, 10, 0.20f}, {14, 3, 0.16f}};
                            float rows = Clamp01(oy + s->head - (v - 0.5f)) * Clamp01(v + 0.5f - oy);

                            for (int k = 0; k < 2; ++k)
                            {
                                float a = w - 46 + stripes[k][0] - (v - oy) * 0.5f, b = a + stripes[k][1];
                                float cov = Clamp01(u + 0.5f - a) - Clamp01(u + 0.5f - b);

                                Paint(&p, white, stripes[k][2] * cov * rows * covI);
                            }
                        }
                    }
                    Paint(&p, white, gloss * covI);
                    {
                        float rim = 0.875f - fabsf(d + 1.9f);

                        if (rim > 0.75f) rim = 0.75f;
                        if (rim > 0.0f)
                            Paint(&p, white, 0.75f * rim * fade);
                    }
                    if (scan)
                        Paint(&p, black, 0.045f * covI);
                }
            }
            {
                /* Each layer lerps towards its colour: what it adds is premultiplied already. */
                int t = (int)(p.t * 255.0f + 0.5f), r = (int)(p.r + 0.5f), g = (int)(p.g + 0.5f), b = (int)(p.b + 0.5f);

                outT[i * ph + j] = (u8)(t > 255 ? 255 : t);
                outC[i * ph + j] = (r > 255 ? 31 : (r * 31 + 127) / 255) << 11 | (g > 255 ? 63 : (g * 63 + 127) / 255) << 5
                                 | (b > 255 ? 31 : (b * 31 + 127) / 255);
            }
        }
    }
}

/*
 * A plate's picture packed, one block: for each of its pw columns the one
 * kept for it (col), then the kept columns' c and their t, ph each. A
 * column is kept when it differs from the one before it.
 */
#define PLATE_MAX_W 400
#define PLATE_MAX_H 300

static size_t PlateBlockBytes(int pw, int ph, int cols)
{
    return (size_t)pw * sizeof(u16) + (size_t)cols * ph * 3;
}

static void PlateSplit(u8 *block, int pw, int ph, int cols, u16 **col, u16 **c, u8 **t)
{
    *col = (u16 *)block;
    *c = *col + pw;
    *t = (u8 *)(*c + (size_t)cols * ph);
}

/* A picture made (t and c, column by column) packed into a block of its own;
 * NULL without memory. */
static u8 *PlatePack(const u8 *t, const u16 *c, int pw, int ph, int *colsOut)
{
    u16 index[PLATE_MAX_W], *col, *pc;
    u8 *block, *pt;
    int cols = 0;

    if (pw < 1 || pw > PLATE_MAX_W || ph < 1)
        return NULL;
    for (int i = 0; i < pw; ++i)
    {
        if (i == 0 || memcmp(t + i * ph, t + (i - 1) * ph, ph) != 0
         || memcmp(c + i * ph, c + (i - 1) * ph, ph * sizeof(u16)) != 0)
            ++cols;
        index[i] = cols - 1;
    }
    block = malloc(PlateBlockBytes(pw, ph, cols));
    if (!block)
        return NULL;
    PlateSplit(block, pw, ph, cols, &col, &pc, &pt);
    memcpy(col, index, pw * sizeof(u16));
    for (int i = 0; i < pw; ++i)
        if (i == 0 || index[i] != index[i - 1])
        {
            memcpy(pc + index[i] * ph, c + i * ph, ph * sizeof(u16));
            memcpy(pt + index[i] * ph, t + i * ph, ph);
        }
    *colsOut = cols;
    return block;
}

/* The plates made so far; when they are too many, all are made again. */
#define PLATE_PICS   128
#define PLATE_BUDGET (2048u * 1024u)
/* How many plates and labels may still be made: -1 for any number. */
static int sBuilds = -1;

static bool MayBuild(void)
{
    if (sBuilds == 0)
        return false;
    if (sBuilds > 0)
        sBuilds--;
    return true;
}

typedef struct
{
    PlateSpec spec;
    bool8 odd;
    u16 pw, ph;
    size_t bytes;
    u8 *block;
    u16 *col, *c;
    u8 *t;
} PlatePic;
static PlatePic sPlates[PLATE_PICS];
static int sPlateCount;
static size_t sPlateBytes;

static const PlatePic *PlatePicture(const PlateSpec *s, bool8 odd)
{
    int pw = s->w + PLATE_ML + PLATE_MR, ph = s->h + PLATE_MT + PLATE_MB, cols;
    PlatePic *p;
    u16 *c;
    u8 *t;

    for (int i = 0; i < sPlateCount; i++)
        if (sPlates[i].odd == odd && memcmp(&sPlates[i].spec, s, sizeof(*s)) == 0)
            return &sPlates[i];
    if (!MayBuild())
        return NULL;
    if (sPlateCount == PLATE_PICS || sPlateBytes > PLATE_BUDGET)
    {
        while (sPlateCount > 0)
            free(sPlates[--sPlateCount].block);
        sPlateBytes = 0;
    }
    p = &sPlates[sPlateCount];
    t = malloc(pw * ph);
    c = malloc(pw * ph * sizeof(u16));
    p->block = NULL;
    if (t != NULL && c != NULL)
    {
        RenderPlateRows(s, t, c, odd, 0, ph);
        p->block = PlatePack(t, c, pw, ph, &cols);
    }
    free(t);
    free(c);
    if (p->block == NULL)
        return NULL;
    PlateSplit(p->block, pw, ph, cols, &p->col, &p->c, &p->t);
    p->spec = *s;
    p->odd = odd;
    p->pw = pw;
    p->ph = ph;
    p->bytes = PlateBlockBytes(pw, ph, cols);
    sPlateBytes += p->bytes;
    sPlateCount++;
    return p;
}

/* Two RGB565 pixels added, each channel saturating. */
static inline u16 Add565(u16 a, u16 b)
{
    int r = (a >> 11) + (b >> 11), g = ((a >> 5) & 63) + ((b >> 5) & 63), bl = (a & 31) + (b & 31);

    return (u16)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (bl > 31 ? 31 : bl));
}

/*
 * Add565 of c and p's channels each times t / 255 (Div255's rounding), t
 * 0..255. Red and blue go through as two 16-bit lanes of one word, red at
 * bit 16: one multiply and one Div255 for both, no lane carrying into the
 * other (31 * 255 + 128 + 255 < 65536).
 */
static inline u16 Blend565(u16 p, int t, u16 c)
{
    u32 rb = ((u32)(p & 0xF800) << 5 | (p & 0x1Fu)) * (u32)t + 0x00800080u;
    u32 g = ((p >> 5) & 63u) * (u32)t + 128u, r, b;

    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    g = ((g + (g >> 8)) >> 8) + ((c >> 5) & 63u);
    rb += (u32)(c >> 11) << 16 | (c & 31u);
    r = rb >> 16;
    b = rb & 0xFFFFu;
    return (u16)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
}

/* A plate with its top left at (x, y). Returns the top of its face, lower when
 * it is pressed. */
static int DrawPlate(int x, int y, const PlateSpec *s)
{
    int x0 = x - PLATE_ML, y0 = y - PLATE_MT, i0, i1, j0, j1;
    const PlatePic *p = PlatePicture(s, (y0 & 1) != 0);

    if (p == NULL)
    {
        /* No memory for its picture: a flat face, so that the screen works. */
        Fill(x, y, s->w, s->h, PackRgb(s->base.r, s->base.g, s->base.b));
        return y;
    }
    i0 = max(0, sClip.left - x0);
    j0 = max(0, sClip.top - y0);
    i1 = min(p->pw, sClip.right - x0);
    j1 = min(p->ph, sClip.bottom - y0);
    for (int i = i0; i < i1; i++)
    {
        u16 *dst = sCanvas + (x0 + i) * SCREEN_H + SCREEN_H - 1 - (y0 + j0);
        const u8 *t = p->t + p->col[i] * p->ph + j0;
        const u16 *c = p->c + p->col[i] * p->ph + j0;

        for (int j = j0; j < j1; j++, dst--, t++, c++)
            *dst = *t == 255 ? Add565(*dst, *c) : *t == 0 ? *c : Blend565(*dst, *t, *c);
    }
    return y + (s->state == PLATE_STATE_PRESSED ? PLATE_SINK : 0);
}

/* The menu's: the cream end `cream` wide (0: none), slanted by `slope`
 * hundredths. */
static int PlateEx(int x, int y, int w, int h, Rgb base, u8 state, int cream, int slope)
{
    PlateSpec s;

    memset(&s, 0, sizeof(s));
    s.w = w;
    s.h = h;
    s.cream = cream;
    s.cut = h / 5 < 3 ? 3 : h / 5 > 5 ? 5 : h / 5;
    s.slope = slope;
    s.state = state;
    s.base = base;
    return DrawPlate(x, y, &s);
}

static int Plate(int x, int y, int w, int h, Rgb base, u8 state)
{
    return PlateEx(x, y, w, h, base, state, 0, 30);
}
