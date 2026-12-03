/*
 * The bottom screen: the region map, the party, the bag, the trainer card,
 * saving and the options, all by touch, while the game runs on the top screen.
 *
 *   y 0..10    a dark strip
 *   y 12..36   the registered item, the title, the clock and RUN
 *   y 38..202  the page
 *   y 204..240 the dock, one button a page
 *
 * In a battle it has the battle's menus instead (3ds_bottom_battle.inc).
 *
 * The pages are read from the game's own variables. Where something has to
 * happen, the game does it: a tap becomes a request that the game takes up
 * where it handles the START button (compat/port_touch.h), so its rules and
 * dialogs apply. A screen of the game's that a tap opened (the party menu, the
 * bag, the Pokedex) is shown here, in a window, and the top screen keeps the
 * world. The console's buttons work it, as always.
 *
 * The CPU draws into a canvas, and only when something shown on it has changed:
 * the values are gathered in a struct and compared with the last drawing's.
 *
 * The design is Emerald 3DS 0.5's bottom screen (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0). Its plates
 * (3ds_bottom_plate.inc), icons (3ds_bottom_art.h) and backdrop
 * (3ds_bottom_backdrop.bin, made by its scripts/gen_menu_art.py) are used here,
 * and the pages have its measures and colours, after 3ds_bottom_ui.c,
 * 3ds_bottom_shell.inc, 3ds_bottom_field.inc, 3ds_bottom_game.inc and
 * 3ds_bottom_options.inc. Changes: written anew for FireRed's data, map, bag
 * and options, with the game's screens reached through the START menu and this
 * port's software picture instead of the GPU's.
 *
 * A bridge unit: game headers and the C library, no libctru.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "battle.h"
#include "battle_anim.h"
#include "battle_controllers.h"
#include "battle_interface.h"
#include "battle_main.h"
#include "data.h"
#include "event_data.h"
#include "item.h"
#include "item_menu.h"
#include "item_menu_icons.h"
#include "graphics.h"
#include "mail_data.h"
#include "m4a.h"
#include "main.h"
#include "money.h"
#include "overworld.h"
#include "palette.h"
#include "party_menu.h"
#include "pokedex.h"
#include "pokemon.h"
#include "pokemon_icon.h"
#include "region_map.h"
#include "safari_zone.h"
#include "script.h"
#include "sound.h"
#include "start_menu.h"
#include "string_util.h"
#include "task.h"
#include "text.h"
#include "util.h"
#include "wild_encounter.h"
#include "constants/battle_script_commands.h"
#include "constants/items.h"
#include "constants/moves.h"
#include "constants/region_map_sections.h"
#include "constants/songs.h"
#include "constants/trainers.h"
#include "port_touch.h"
#include "3ds_bottom.h"
#include "3ds_bottom_art.h"
#include "3ds_extras.h"
#include "3ds_platform.h"
#include "port_extras.h"
#include "3ds_test.h"

/* The game's malloc.h renames these to its own heap. */
#undef malloc
#undef calloc
#undef free

/* ── Canvas ───────────────────────────────────────────────────────────────── */

#define SCREEN_W CTR_BOTTOM_WIDTH
#define SCREEN_H CTR_BOTTOM_HEIGHT

/* The framebuffer's layout: columns from left to right, each from the bottom
 * of the screen up. */
static u16 sCanvas[SCREEN_W * SCREEN_H];
/* Emerald 3DS's backdrop, in the same layout. */
__asm__(".pushsection .rodata\n.balign 4\nsBackdrop: .incbin \"src/3ds_bottom_backdrop.bin\"\n.popsection");
extern const u16 sBackdrop[SCREEN_W * SCREEN_H] __asm__("sBackdrop");
/* Nothing is drawn outside this: lists scroll under their frames. */
static struct { int left, top, right, bottom; } sClip;

typedef struct { u8 r, g, b; } Rgb;

static u16 PackRgb(int r, int g, int b)
{
    return (u16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

static u16 FromGba(u16 color)
{
    u32 r = color & 0x1F, g = (color >> 5) & 0x1F, b = (color >> 10) & 0x1F;

    return (u16)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
}

static void ClipTo(int left, int top, int width, int height)
{
    sClip.left = left;
    sClip.top = top;
    sClip.right = left + width;
    sClip.bottom = top + height;
}

static void ClipOff(void)
{
    ClipTo(0, 0, SCREEN_W, SCREEN_H);
}

static void Fill(int x, int y, int width, int height, u16 color)
{
    int right = min(x + width, sClip.right), bottom = min(y + height, sClip.bottom);

    x = max(x, sClip.left);
    y = max(y, sClip.top);
    for (; x < right; x++)
    {
        u16 *out = &sCanvas[x * SCREEN_H + SCREEN_H - bottom];

        for (int n = bottom - y; n > 0; n--)
            *out++ = color;
    }
}

static void Put(int x, int y, u16 color)
{
    if (x >= sClip.left && x < sClip.right && y >= sClip.top && y < sClip.bottom)
        sCanvas[x * SCREEN_H + SCREEN_H - 1 - y] = color;
}

#include "3ds_bottom_plate.inc"

/* Emerald 3DS's colours. */
static const Rgb sEmerald = {88, 192, 128}, sLight = {236, 246, 238}, sOffGrey = {150, 156, 166},
                 sYGreen = {120, 200, 96}, sWildOff = {96, 160, 128}, sCream = {252, 245, 234},
                 sSlate = {96, 128, 176}, sCancelGrey = {120, 128, 140}, sCardGreen = {72, 160, 112},
                 sGroupOff = {214, 234, 220}, sBlue = {56, 144, 216}, sRedPlate = {216, 88, 80};
#define RULE    PackRgb(228, 218, 202)
#define ODD_ROW PackRgb(243, 234, 219)

#define DOCK_Y 204

/* A window's frame: a soft shadow, an ink outline with its corners cut, a cream
 * rim fading down, and inside it, 2 pixels in, the hole for the picture. */
static void Frame(int x, int y, int w, int h)
{
    static const Rgbf ink = {22, 28, 38}, shadow = {8, 36, 24}, rimTop = {252, 245, 234}, rimLow = {236, 224, 208};

    for (int px = max(0, x - 6); px < min(SCREEN_W, x + w + 6); px++)
        for (int py = max(0, y - 6); py < min(SCREEN_H, y + h + 8); py++)
        {
            float u = px + 0.5f, v = py + 0.5f, hole;
            u16 *out = &sCanvas[px * SCREEN_H + SCREEN_H - 1 - py];
            Px p = {1.0f, 0, 0, 0};

            /* The picture covers the middle. */
            if (px >= x + 6 && px < x + w - 6 && py == y + 6)
                py = y + h - 6;
            hole = Cover(ChamferDist(u, v, x + 2, y + 2, w - 4, h - 4, 3));
            if (hole >= 1.0f)
                continue;
            Paint(&p, shadow, 0.55f * Blurred(ChamferDist(u, v, x, y + 3.5f, w, h, 4), 1.2f));
            Paint(&p, ink, Cover(ChamferDist(u, v, x, y, w, h, 4)));
            Paint(&p, Mixf(rimTop, rimLow, Clamp01((v - y) / h)),
                  Cover(ChamferDist(u, v, x + 1.2f, y + 1.2f, w - 2.4f, h - 2.4f, 4)));
            Paint(&p, ink, hole);
            *out = PackRgb((int)((*out >> 11) * 255 / 31 * p.t + p.r + 0.5f),
                           (int)(((*out >> 5) & 63) * 255 / 63 * p.t + p.g + 0.5f),
                           (int)((*out & 31) * 255 / 31 * p.t + p.b + 0.5f));
        }
}

/* A cream plate whose face is one flat colour: a list's ground. */
static void FlatPlate(int x, int y, int w, int h)
{
    int c = h / 5 < 3 ? 3 : h / 5 > 5 ? 5 : h / 5;

    Plate(x, y, w, h, sCream, PLATE_STATE_NORMAL);
    Fill(x + 2, y + c, w - 4, h - 2 * c, PackRgb(sCream.r, sCream.g, sCream.b));
    Fill(x + c, y + 2, w - 2 * c, h - 4, PackRgb(sCream.r, sCream.g, sCream.b));
}

/* A small solid arrow, 4x7. */
static void Arrow(int x, int y, int dir, u16 color)
{
    for (int i = 0; i < 4; i++)
        Fill(dir < 0 ? x + i : x + 3 - i, y + 3 - i, 1, 2 * i + 1, color);
}

/* ── Game graphics ────────────────────────────────────────────────────────── */

/* 4-bit tiles in reading order, colour 0 transparent. */
static void DrawTiles(const u8 *tiles, int tilesWide, int tilesHigh, const u16 *palette,
                      int x, int y, int scale)
{
    for (int ty = 0; ty < tilesHigh; ty++)
        for (int tx = 0; tx < tilesWide; tx++, tiles += 32)
            for (int i = 0; i < 64; i++)
            {
                int color = (tiles[i >> 1] >> ((i & 1) * 4)) & 15;

                if (color == 0)
                    continue;
                if (scale == 1)
                    Put(x + tx * 8 + (i & 7), y + ty * 8 + (i >> 3), FromGba(palette[color]));
                else
                    Fill(x + (tx * 8 + (i & 7)) * scale, y + (ty * 8 + (i >> 3)) * scale,
                         scale, scale, FromGba(palette[color]));
            }
}

static void GreyPalette(const u16 *from, u16 *to)
{
    for (int i = 0; i < 16; i++)
    {
        int r = from[i] & 31, g = (from[i] >> 5) & 31, b = (from[i] >> 10) & 31;
        int luma = (r * 299 + g * 587 + b * 114 + 500) / 1000;

        to[i] = luma | luma << 5 | luma << 10;
    }
}

/* A square icon with its visible pixels centred on a point. */
static void DrawIcon(const u8 *tiles, int size, const u16 *palette, int cx, int cy, bool grey)
{
    int left = size * 8, top = size * 8, right = -1, bottom = -1;
    u16 greys[16];

    for (int y = 0; y < size * 8; y++)
        for (int x = 0; x < size * 8; x++)
        {
            int at = ((y >> 3) * size + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1);

            if (((tiles[at] >> ((x & 1) * 4)) & 15) == 0)
                continue;
            left = min(left, x);
            right = max(right, x);
            top = min(top, y);
            bottom = max(bottom, y);
        }
    if (right < 0)
        return;
    if (grey)
    {
        GreyPalette(palette, greys);
        palette = greys;
    }
    DrawTiles(tiles, size, size, palette, cx - (left + right + 1) / 2, cy - (top + bottom + 1) / 2, 1);
}

/* The unpacked size is in the header of the GBA's LZ data. Larger than the
 * buffer means that something is wrong, and nothing is unpacked. */
static bool Unpack(const void *packed, void *out, u32 size)
{
    if (packed == NULL || (*(const u32 *)packed >> 8) > size)
        return false;
    LZ77UnCompWram(packed, out);
    return true;
}

/* An item's icon: 24x24 pixels. */
static void DrawItem(int item, int cx, int cy, int scale, bool grey)
{
    static u32 tiles[24 * 24 / 8], palette[16 / 2];

    if (!Unpack(GetItemIconGfxPtr(item, ITEMICON_TILES), tiles, sizeof(tiles))
     || !Unpack(GetItemIconGfxPtr(item, ITEMICON_PAL), palette, sizeof(palette)))
        return;
    if (scale == 1)
        DrawIcon((const u8 *)tiles, 3, (const u16 *)palette, cx, cy, grey);
    else
        DrawTiles((const u8 *)tiles, 3, 3, (const u16 *)palette, cx - 12 * scale, cy - 12 * scale, scale);
}

/* ── Text, in the game's fonts ────────────────────────────────────────────── */

/* The game's character codes for the ASCII used here; '~' is é. */
static const u8 *Ascii(const char *text)
{
    static u8 out[64];
    u32 i;

    for (i = 0; text[i] != 0 && i < sizeof(out) - 1; i++)
    {
        char c = text[i];

        if (c >= 'A' && c <= 'Z')
            out[i] = CHAR_A + (c - 'A');
        else if (c >= 'a' && c <= 'z')
            out[i] = CHAR_a + (c - 'a');
        else if (c >= '0' && c <= '9')
            out[i] = CHAR_0 + (c - '0');
        else
        {
            switch (c)
            {
            case '~': out[i] = CHAR_e_ACUTE; break;
            case '.': out[i] = CHAR_PERIOD; break;
            case ',': out[i] = CHAR_COMMA; break;
            case ':': out[i] = CHAR_COLON; break;
            case '/': out[i] = CHAR_SLASH; break;
            case '-': out[i] = CHAR_HYPHEN; break;
            case '\'': out[i] = CHAR_SGL_QUOTE_RIGHT; break;
            case '!': out[i] = CHAR_EXCL_MARK; break;
            case '?': out[i] = CHAR_QUESTION_MARK; break;
            case '$': out[i] = CHAR_CURRENCY; break;
            case '*': out[i] = CHAR_MULT_SIGN; break;
            case '%': out[i] = CHAR_PERCENT; break;
            case '^': out[i] = CHAR_LV; break;
            default:  out[i] = CHAR_SPACE; break;
            }
        }
    }
    out[i] = EOS;
    return out;
}

/* White has an ink outline, for coloured plates; the others a shadow. */
typedef struct { u16 ink, shadow; bool8 outlined; } Style;
#define STYLE(r, g, b, sr, sg, sb, o) \
    { (r) >> 3 << 11 | (g) >> 2 << 5 | (b) >> 3, (sr) >> 3 << 11 | (sg) >> 2 << 5 | (sb) >> 3, o }
static const Style sWhite = STYLE(255, 255, 255, 22, 28, 38, TRUE), sInk = STYLE(56, 56, 64, 208, 200, 188, FALSE),
                   sGreen = STYLE(40, 128, 80, 200, 232, 208, FALSE), sGrey = STYLE(132, 128, 124, 228, 220, 206, FALSE),
                   sMale = STYLE(64, 136, 248, 200, 216, 248, FALSE), sFemale = STYLE(248, 96, 96, 248, 200, 200, FALSE);

static void Glyph(u8 character, int font)
{
    if (font == FONT_SMALL)
        DecompressGlyph_Small(character, FALSE);
    else
        DecompressGlyph_Normal(character, FALSE);
}

static int GlyphPixel(int x, int y)
{
    /* Four tiles: above left and right, below left and right. */
    return (gGlyphInfo.pixels[((y >> 3) * 2 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)] >> ((x & 1) * 4)) & 15;
}

static bool TextEnds(const u8 *text, int i)
{
    return i >= 64 || text[i] >= CHAR_DYNAMIC;
}

static int Width(const u8 *text, int font)
{
    int width = 0;

    for (int i = 0; !TextEnds(text, i); i++)
    {
        Glyph(text[i], font);
        width += gGlyphInfo.width;
    }
    return width;
}

/* A string of the game's. The glyph functions use the colours of the game's
 * text printer, which may be in the middle of a message: Bottom_Step puts them
 * back. Returns where the text ends. */
static int Text(int x, int y, const u8 *text, int font, const Style *style)
{
    for (int pass = 0; pass < 2; pass++)
    {
        int at = x;

        for (int i = 0; !TextEnds(text, i); i++)
        {
            Glyph(text[i], font);
            for (int gx = 0; gx < gGlyphInfo.width; gx++)
                for (int gy = 0; gy < gGlyphInfo.height; gy++)
                {
                    int value = GlyphPixel(gx, gy);

                    if (pass == 1 && value == 1)
                        Put(at + gx, y + gy, style->ink);
                    else if (pass == 0 && style->outlined && value == 1)
                        Fill(at + gx - 1, y + gy - 1, 3, 3, style->shadow);
                    else if (pass == 0 && !style->outlined && value == 2)
                        Put(at + gx, y + gy, style->shadow);
                }
            at += gGlyphInfo.width;
        }
        if (pass == 1)
            return at;
    }
    return x;
}

/* One line on a plate, `pad` in from its sides: aligned 'l', 'c' or 'r', in the
 * small font if it doesn't fit, and centred by its capitals. */
static int TextIn(const u8 *text, int x, int y, int w, int h, int font, char align, const Style *style, int pad)
{
    int width = Width(text, font);

    if (width > w - 2 * pad && font != FONT_SMALL)
    {
        font = FONT_SMALL;
        width = Width(text, font);
    }
    y += font == FONT_SMALL ? (h - 8) / 2 - 3 : (h - 10) / 2 - 2;
    x += align == 'c' ? (w - width) / 2 : align == 'r' ? w - pad - width : pad;
    return Text(x, y, text, font, style);
}

/* The normal font, or the small one if the text is wider than that. */
static int Fit(const u8 *text, int width)
{
    return Width(text, FONT_NORMAL) > width ? FONT_SMALL : FONT_NORMAL;
}

static void TextRight(int right, int y, const u8 *text, int font, const Style *style)
{
    Text(right - Width(text, font), y, text, font, style);
}

/* ── What is shown ────────────────────────────────────────────────────────── */

/* The header. */
#define HEAD_Y  12
#define HEAD_H  24
#define ITEM_X  2
#define TITLE_X 34
#define TITLE_W 166
#define CLOCK_X 202
#define CLOCK_W 84
#define RUN_X   288
#define TILE_W  30

/* The dock. */
#define DOCK_TOP 207
#define DOCK_H   30
#define DOCK_GAP 2
#define DOCK_W   ((316 - (PAGE_COUNT - 1) * DOCK_GAP) / PAGE_COUNT)

/* The page. */
#define AREA_X 4
#define AREA_Y 38
#define AREA_W 312
#define AREA_H 164

/* The window of the game's screens, 240x160 inside a frame of 2 pixels, and
 * the map's. */
#define WINDOW_X ((SCREEN_W - CTR_GBA_WIDTH) / 2)
#define WINDOW_Y (AREA_Y + 2)
/* In a battle, with CANCEL under it. */
#define BATTLE_WINDOW_Y 20
#define MAP_W    248
#define MAP_H    160
#define MAP_X    ((SCREEN_W - MAP_W) / 2)
#define MAP_Y    WINDOW_Y

/* The most groups that a tab of the options has. */
#define OPTION_GROUPS 3

enum { PAGE_MAP, PAGE_POKEDEX, PAGE_PARTY, PAGE_BAG, PAGE_CARD, PAGE_SAVE, PAGE_OPTION, PAGE_COUNT };

/* What a finger can be on. */
enum
{
    SPOT_NONE,
    SPOT_DOCK,                              /* + page */
    SPOT_ITEM = SPOT_DOCK + PAGE_COUNT,     /* the registered item */
    SPOT_RUN,
    SPOT_ZOOM,
    SPOT_MAP,
    SPOT_CANCEL,                            /* back to the map */
    SPOT_FLIP,
    SPOT_YES,
    SPOT_POCKET_BACK,
    SPOT_POCKET_NEXT,
    SPOT_LOG,
    SPOT_TITLE,                             /* between the map and the wild list */
    SPOT_WILD,                              /* the next page of the list */
    SPOT_TAB,                               /* + tab of the options */
    SPOT_GROUP = SPOT_TAB + 4,              /* + place in the tab */
    SPOT_MON = SPOT_GROUP + OPTION_GROUPS,              /* + party slot */
    SPOT_OPTION = SPOT_MON + PARTY_SIZE,    /* + row */
    SPOT_ACTION = SPOT_OPTION + 8,          /* + FIGHT, BAG, POKeMON, RUN */
    SPOT_BALL = SPOT_ACTION + 4,            /* throws the ball shown */
    SPOT_BALL_BACK,
    SPOT_BALL_NEXT,
    SPOT_MOVE,                              /* + move */
    SPOT_TARGET = SPOT_MOVE + 4,            /* + place on the field */
    SPOT_ANSWER = SPOT_TARGET + 4,          /* + YES, NO */
    SPOT_BACK = SPOT_ANSWER + 2,            /* B */
    SPOT_ROW,                               /* + place in the pocket */
};

#define MAX_ITEMS 64

/* A species of the area's wild list. */
#define WILD_ROWS 6
struct WildShown
{
    u16 species;
    u8 min, max, percent, seen;
};

struct MonShown
{
    u16 species; /* SPECIES_EGG for an egg */
    u16 hp, maxHp;
    u8 level, gender, status, holdsItem;
    u8 name[POKEMON_NAME_LENGTH + 1];
    u32 personality;
};

/* What the game waits for in a battle. */
enum { ASK_NONE, ASK_ACTION, ASK_MOVE, ASK_TARGET, ASK_YES_NO };

struct TargetShown
{
    u16 species, hp, maxHp;
    u8 level, gender, live;
    u8 name[POKEMON_NAME_LENGTH + 1];
    u32 personality;
};

struct BattleShown
{
    u8 on, ask, battler, cursor, blink;
    u8 safari, safariBalls, ballKinds;
    u16 ball, ballCount; /* the one that a tap throws */
    u8 party[PARTY_SIZE];
    u16 moves[MAX_MON_MOVES];
    u8 pp[MAX_MON_MOVES], maxPp[MAX_MON_MOVES];
    struct TargetShown targets[MAX_BATTLERS_COUNT];
};

/* Compared byte by byte with what was last drawn, so only plain values, and
 * all of it cleared at the start. */
struct Shown
{
    u8 playing, page, log;
    u8 free;     /* the game would take a request now */
    u8 window;   /* a screen of the game's is shown here */
    u8 hasPokedex, hasParty, canSave, hasShoes, run;
    u8 pressed;  /* SPOT_ */
    u16 minute;  /* of the day */
    u16 registered;

    struct MonShown mons[PARTY_SIZE];

    u8 pocket, itemCount, itemChosen;
    s16 itemScroll;
    struct ItemSlot items[MAX_ITEMS];

    u8 mapKnown, mapRegion, zoom;
    u8 picked, pickX, pickY; /* the square that was tapped */
    u8 mapX, mapY;           /* the player, in the map's squares */
    s16 viewX, viewY;        /* top left of the enlarged view */
    u16 mapSection;          /* whose name is shown */
    u8 wild, wildPage, wildPages, wildMethod, wildCount;
    u16 repel;               /* steps left */
    struct WildShown wildRows[WILD_ROWS];

    u16 trainerId, seen, caught, hours;
    u8 minutes, badges, gender, place;
    u32 money;
    u8 name[PLAYER_NAME_LENGTH + 1];
    u8 options[6];
    u8 extras[EXTRA_COUNT];
    u8 optionGroup;

    /* The back of the card. */
    u8 cardBack;
    struct BattleShown battle;
    u32 hallOfFame; /* play time */
    u16 linkWins, linkLosses, trades;
};

static struct Shown sNow, sDrawn;
static u32 sStep;
static bool sEverDrawn, sRunChosen;
static u32 sBackUntil; /* B is held for the game until this step */

/* A string's first characters, with nothing behind the end that could make two
 * equal strings look different. */
static void CopyName(u8 *dest, const u8 *source, int size)
{
    int i;

    for (i = 0; i < size - 1 && source[i] != EOS; i++)
        dest[i] = source[i];
    for (; i < size; i++)
        dest[i] = EOS;
}

/* ── Pokemon ──────────────────────────────────────────────────────────────── */

#define PARTY_LEFT_W  104
#define PARTY_RIGHT_X (AREA_X + PARTY_LEFT_W + 4)
#define PARTY_RIGHT_W (AREA_W - PARTY_LEFT_W - 4)
#define PARTY_ROW     33
#define PARTY_ROW_H   30

static void MonPlate(int slot, int *x, int *y, int *w, int *h)
{
    *x = slot == 0 ? AREA_X : PARTY_RIGHT_X;
    *y = slot == 0 ? AREA_Y : AREA_Y + (slot - 1) * PARTY_ROW;
    *w = slot == 0 ? PARTY_LEFT_W : PARTY_RIGHT_W;
    *h = slot == 0 ? 84 : PARTY_ROW_H;
}

static void GatherParty(void)
{
    for (int i = 0; i < PARTY_SIZE; i++)
    {
        struct Pokemon *mon = &gPlayerParty[i];
        struct MonShown *m = &sNow.mons[i];
        u8 name[POKEMON_NAME_LENGTH + 10];
        u16 item;

        memset(m, 0, sizeof(*m));
        m->species = GetMonData(mon, MON_DATA_SPECIES_OR_EGG);
        if (m->species == SPECIES_NONE || m->species > SPECIES_EGG)
        {
            m->species = SPECIES_NONE;
            continue;
        }
        m->personality = GetMonData(mon, MON_DATA_PERSONALITY);
        GetMonData(mon, MON_DATA_NICKNAME, name);
        CopyName(m->name, name, sizeof(m->name));
        if (m->species == SPECIES_EGG)
            continue;
        m->hp = GetMonData(mon, MON_DATA_HP);
        m->maxHp = GetMonData(mon, MON_DATA_MAX_HP);
        m->level = GetMonData(mon, MON_DATA_LEVEL);
        m->gender = GetMonGender(mon);
        m->status = GetAilmentFromStatus(GetMonData(mon, MON_DATA_STATUS));
        item = GetMonData(mon, MON_DATA_HELD_ITEM);
        m->holdsItem = item == ITEM_NONE ? 0 : ItemIsMail(item) ? 2 : 1;
    }
}

/* The game's HP bar, with its own colours and its own arithmetic. */
static void HpBar(int x, int y, int w, int hp, int maxHp)
{
    int level = maxHp != 0 ? GetHPBarLevel(hp, maxHp) : 0, filled = maxHp != 0 ? GetScaledHPFraction(hp, maxHp, w - 2) : 0;
    u16 color = level >= 3 ? PackRgb(112, 248, 168) : level == 2 ? PackRgb(248, 224, 0) : PackRgb(248, 88, 56);
    u16 dark = level >= 3 ? PackRgb(88, 208, 128) : level == 2 ? PackRgb(200, 168, 0) : PackRgb(200, 56, 40);

    Fill(x, y, w, 5, PackRgb(40, 48, 56));
    Fill(x + 1, y + 1, w - 2, 3, PackRgb(88, 96, 104));
    Fill(x + 1, y + 1, filled, 2, color);
    Fill(x + 1, y + 3, filled, 1, dark);
}

static bool IsFainted(const struct MonShown *m)
{
    return m->hp == 0 && m->species != SPECIES_EGG;
}

/* The two pictures of an icon are the steps of its walk. */
static void DrawMon(int slot)
{
    const struct MonShown *m = &sNow.mons[slot];
    int x, y, w, h, frame = !IsFainted(m) && (sStep / 16) % 2 != 0;

    MonPlate(slot, &x, &y, &w, &h);
    if (sNow.pressed == SPOT_MON + slot)
        y += PLATE_SINK;
    x += slot == 0 ? 19 : 18;
    y += slot == 0 ? 20 : 15;
    DrawIcon(GetMonIconPtr(m->species, m->personality, frame), 4, gMonIconPalettes[gMonIconPaletteIndices[m->species]],
             x, y, IsFainted(m));
    if (m->holdsItem)
        DrawTiles((const u8 *)Port_HoldIcons() + (m->holdsItem - 1) * 32, 1, 1, Port_HoldIconPalette(), x, y + 6, 1);
}

static void DrawParty(void)
{
    /* In the order of the AILMENT_ numbers. */
    static const struct { const char *name; Rgb color; } ailments[] = {
        { "", { 0, 0, 0 } }, { "PSN", { 168, 72, 168 } }, { "PAR", { 200, 160, 16 } }, { "SLP", { 120, 120, 136 } },
        { "FRZ", { 72, 152, 200 } }, { "BRN", { 216, 88, 48 } }, { "PKRS", { 168, 72, 168 } }, { "FNT", { 176, 40, 40 } },
    };
    bool pressed = sNow.pressed == SPOT_CANCEL;
    int oy;

    for (int i = 0; i < PARTY_SIZE; i++)
    {
        const struct MonShown *m = &sNow.mons[i];
        int x, y, w, h, sx, sy;
        char text[16];

        MonPlate(i, &x, &y, &w, &h);
        if (m->species == SPECIES_NONE)
        {
            if (i == 0)
                PlateEx(x, y, w, h, sEmerald, PLATE_STATE_NORMAL, 40, 25);
            else
                Plate(x, y, w, h, sGroupOff, PLATE_STATE_NORMAL);
            continue;
        }
        oy = PlateEx(x, y, w, h, i == 0 ? sEmerald : IsFainted(m) ? sRedPlate : sBlue,
                     sNow.pressed == SPOT_MON + i ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL, i == 0 ? 40 : 36, i == 0 ? 25 : 30);
        DrawMon(i);
        if (i == 0)
            Text(x + 8, oy + 41, m->name, Fit(m->name, 90), &sWhite);
        else
            TextIn(m->name, x + 44, oy + 1, 80, 16, FONT_NORMAL, 'l', &sWhite, 0);
        if (m->species == SPECIES_EGG)
            continue;
        snprintf(text, sizeof(text), "Lv%d", m->level);
        if (i == 0)
            TextRight(x + 98, oy + 7, Ascii(text), FONT_SMALL, &sWhite);
        else
            Text(x + 44, oy + 16, Ascii(text), FONT_SMALL, &sWhite);
        if (m->gender != MON_GENDERLESS)
        {
            u8 sign[2] = { m->gender == MON_MALE ? CHAR_MALE : CHAR_FEMALE, EOS };

            Text(x + (i == 0 ? 88 : 74), oy + (i == 0 ? 21 : 16), sign, FONT_SMALL, m->gender == MON_MALE ? &sMale : &sFemale);
        }
        snprintf(text, sizeof(text), "%d/%d", m->hp, m->maxHp);
        if (i == 0)
            HpBar(x + 8, oy + 60, 88, m->hp, m->maxHp);
        else
            HpBar(x + 130, oy + 8, 68, m->hp, m->maxHp);
        TextRight(x + w - (i == 0 ? 6 : 8), oy + (i == 0 ? 68 : 15), Ascii(text), FONT_SMALL, &sWhite);
        sx = x + (i == 0 ? 8 : 92);
        sy = oy + (i == 0 ? 68 : 16);
        if (m->status > 0 && m->status < ARRAY_COUNT(ailments) && !IsFainted(m))
        {
            const Rgb *c = &ailments[m->status].color;

            Fill(sx, sy, 26, 11, PackRgb(22, 28, 38));
            Fill(sx + 1, sy + 1, 24, 9, PackRgb(c->r, c->g, c->b));
            TextIn(Ascii(ailments[m->status].name), sx, sy, 26, 11, FONT_SMALL, 'c', &sWhite, 0);
        }
    }
    oy = Plate(AREA_X, AREA_Y + 87, PARTY_LEFT_W, 44, sCream, PLATE_STATE_NORMAL);
    Text(AREA_X + 8, oy + 6, Ascii(sNow.mons[0].species != SPECIES_NONE ? "Choose a" : "You have no"), FONT_NORMAL, &sInk);
    Text(AREA_X + 8, oy + 21, Ascii("POK~MON."), FONT_NORMAL, &sInk);
    oy = Plate(AREA_X, AREA_Y + 134, PARTY_LEFT_W, 30, pressed ? sEmerald : sSlate,
               pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii("CANCEL"), AREA_X, oy, PARTY_LEFT_W, 30, FONT_NORMAL, 'c', &sWhite, 4);
}

/* ── Bag ──────────────────────────────────────────────────────────────────── */

#define BAG_LEFT_W 104
#define LIST_X     (AREA_X + BAG_LEFT_W + 4)
#define LIST_W     (AREA_W - BAG_LEFT_W - 4 - 12)
#define ROW_H      14
#define LIST_ROWS  8
#define LIST_H     (LIST_ROWS * ROW_H + 6)
#define FOOT_Y     (AREA_Y + LIST_H + 3)
#define FOOT_H     (AREA_H - LIST_H - 3)

static void GatherBag(void)
{
    const struct BagPocket *pocket = &gBagPockets[sNow.pocket];
    int count = 0;

    memset(sNow.items, 0, sizeof(sNow.items));
    if (pocket->itemSlots != NULL)
    {
        for (int i = 0; i < pocket->capacity && count < MAX_ITEMS; i++)
        {
            u16 id = BagGetItemIdByPocketPosition(sNow.pocket + 1, i);

            if (id == ITEM_NONE || id >= ITEMS_COUNT)
                continue;
            sNow.items[count].itemId = id;
            sNow.items[count].quantity = BagGetQuantityByPocketPosition(sNow.pocket + 1, i);
            count++;
        }
    }
    sNow.itemCount = count;
}

static int MaxItemScroll(void)
{
    return max(0, (sNow.itemCount - LIST_ROWS) * ROW_H);
}

static void Dot(int cx, int cy, Rgb color)
{
    for (int dy = -3; dy <= 3; dy++)
        for (int dx = -3; dx <= 3; dx++)
        {
            int d = dx * dx + dy * dy;

            if (d <= 10)
                Put(cx + dx, cy + dy, d > 5 ? PackRgb(24, 88, 56) : PackRgb(color.r, color.g, color.b));
        }
}

static const u8 *ItemText(u16 item, u8 *name)
{
    if (sNow.pocket == POCKET_TM_CASE - 1)
        StringCopy(name, gMoveNames[ItemIdToBattleMoveId(item)]);
    else
        CopyItemName(item, name);
    return name;
}

/* The bag itself, open at the pocket: 64x64 pictures, closed, then open at the
 * balls, the items and the key items. */
static void DrawBagPicture(int x, int y)
{
    static const u8 pictures[NUM_BAG_POCKETS] = { 2, 3, 1, 3, 3 };
    static u32 tiles[0x2000 / 4], palette[16 / 2];

    if (Unpack(sNow.gender == MALE ? gBagMale_Gfx : gBagFemale_Gfx, tiles, sizeof(tiles))
     && Unpack(gBag_Pal, palette, sizeof(palette)))
        DrawTiles((const u8 *)tiles + pictures[sNow.pocket] * 0x800, 8, 8, (const u16 *)palette, x, y, 1);
}

static void DrawBag(void)
{
    static const char *const names[NUM_BAG_POCKETS] = { "ITEMS", "KEY ITEMS", "POK~ BALLS", "TM CASE", "BERRIES" };
    u16 chosen = sNow.itemChosen < sNow.itemCount ? sNow.items[sNow.itemChosen].itemId : ITEM_NONE;
    int oy, length;
    u8 name[48];

    /* The pocket. */
    oy = Plate(AREA_X, AREA_Y, BAG_LEFT_W, 20, sEmerald, PLATE_STATE_NORMAL);
    TextIn(Ascii(names[sNow.pocket]), AREA_X + 10, oy, BAG_LEFT_W - 20, 20, FONT_SMALL, 'c', &sWhite, 2);
    Arrow(AREA_X + 5, oy + 6, -1, PackRgb(255, 255, 255));
    Arrow(AREA_X + BAG_LEFT_W - 9, oy + 6, 1, PackRgb(255, 255, 255));
    DrawBagPicture(AREA_X + (BAG_LEFT_W - 64) / 2, AREA_Y + 26);
    for (int i = 0; i < NUM_BAG_POCKETS; i++)
        Dot(AREA_X + BAG_LEFT_W / 2 + (2 * i - (NUM_BAG_POCKETS - 1)) * 5, AREA_Y + 100, i == sNow.pocket ? sEmerald : sLight);

    /* The list. */
    FlatPlate(LIST_X, AREA_Y, LIST_W, LIST_H);
    ClipTo(0, AREA_Y + 3, SCREEN_W, LIST_H - 6);
    for (int i = 0; i < sNow.itemCount; i++)
    {
        int y = AREA_Y + 3 + i * ROW_H - sNow.itemScroll;
        const Style *style = i == sNow.itemChosen ? &sWhite : &sInk;
        char count[8];

        if (y + ROW_H <= AREA_Y || y >= AREA_Y + LIST_H)
            continue;
        if (i == sNow.itemChosen)
            Plate(LIST_X + 4, y, LIST_W - 8, ROW_H, sEmerald, PLATE_STATE_NORMAL);
        else if (i & 1)
            Fill(LIST_X + 4, y, LIST_W - 8, ROW_H, ODD_ROW);
        TextIn(ItemText(sNow.items[i].itemId, name), LIST_X + 3, y, LIST_W - 50, ROW_H, FONT_SMALL, 'l', style, 6);
        if (sNow.pocket != POCKET_KEY_ITEMS - 1 && sNow.items[i].itemId < ITEM_HM01)
        {
            snprintf(count, sizeof(count), "*%d", sNow.items[i].quantity);
            TextIn(Ascii(count), LIST_X + LIST_W - 50, y, 44, ROW_H, FONT_SMALL, 'r', style, 4);
        }
        else if (sNow.items[i].itemId == sNow.registered)
            TextIn(Ascii("SELECT"), LIST_X + LIST_W - 60, y, 54, ROW_H, FONT_SMALL, 'r',
                   i == sNow.itemChosen ? &sWhite : &sGrey, 4);
    }
    ClipOff();

    Plate(LIST_X + LIST_W + 2, AREA_Y, 10, LIST_H, sGroupOff, PLATE_STATE_NORMAL);
    if (MaxItemScroll() > 0)
    {
        length = max(18, LIST_H * LIST_ROWS / sNow.itemCount);
        Plate(LIST_X + LIST_W + 2, AREA_Y + (LIST_H - length) * sNow.itemScroll / MaxItemScroll(), 10, length,
              sEmerald, PLATE_STATE_NORMAL);
    }

    /* What the item is. */
    oy = Plate(AREA_X, FOOT_Y, AREA_W, FOOT_H, sCream, PLATE_STATE_NORMAL);
    if (chosen != ITEM_NONE)
    {
        const u8 *text = ItemId_GetDescription(chosen);

        DrawItem(chosen, AREA_X + 20, oy + FOOT_H / 2, 1, false);
        for (int line = 0; line < 3 && text != NULL; line++)
        {
            u8 part[64];
            int n = 0;

            while (n < 63 && text[n] != EOS && text[n] != CHAR_NEWLINE && text[n] < CHAR_DYNAMIC)
            {
                part[n] = text[n];
                n++;
            }
            part[n] = EOS;
            Text(AREA_X + 40, oy + 2 + line * 13, part, Fit(part, AREA_W - 48), &sInk);
            if (text[n] != CHAR_NEWLINE)
                break;
            text += n + 1;
        }
    }
}

/* ── Region map ───────────────────────────────────────────────────────────── */

/* The game's map picture is 30x20 tiles, and the map's squares are the tiles
 * from (4, 4) on. Enlarged, the squares are shown at twice their size. */
#define MAP_SQUARES_W 22
#define MAP_SQUARES_H 15
#define MAP_FIRST     4

static u16 sMapPicture[CTR_GBA_WIDTH * CTR_GBA_HEIGHT]; /* column by column */
static int sMapPictureOf = -1;

static void UnpackMap(int region)
{
    static u32 tiles[0x2800 / 4], layout[30 * 20 / 2];
    const u16 *palette = Port_MapGraphic(PORT_MAP_PALETTE);

    if (sMapPictureOf == region)
        return;
    sMapPictureOf = region;
    memset(sMapPicture, 0, sizeof(sMapPicture));
    if (!Unpack(Port_MapGraphic(PORT_MAP_TILES), tiles, sizeof(tiles))
     || !Unpack(Port_MapGraphic(PORT_MAP_LAYOUTS + region), layout, sizeof(layout)))
        return;
    for (int x = 0; x < CTR_GBA_WIDTH; x++)
        for (int y = 0; y < CTR_GBA_HEIGHT; y++)
        {
            u16 entry = ((const u16 *)layout)[y / 8 * 30 + x / 8];
            int px = entry & 0x400 ? 7 - (x & 7) : x & 7, py = entry & 0x800 ? 7 - (y & 7) : y & 7;
            u32 at = (entry & 0x3FF) * 32 + py * 4 + (px >> 1);
            int color = at < sizeof(tiles) ? (((const u8 *)tiles)[at] >> ((px & 1) * 4)) & 15 : 0;

            /* Five palettes; colour 0 shows the backdrop. */
            sMapPicture[x * CTR_GBA_HEIGHT + y] = FromGba(palette[color != 0 ? min(entry >> 12, 4) * 16 + color : 0]);
        }
    /* The button that closes the game's own map, at sea: the sea beside it. */
    for (int x = 196; x < 212 && region == 0; x++)
        memcpy(&sMapPicture[x * CTR_GBA_HEIGHT + 130], &sMapPicture[(x - 16) * CTR_GBA_HEIGHT + 130], 18 * sizeof(u16));
}

/* The enlarged view stays inside the map's squares. */
static void LimitMapView(void)
{
    sNow.viewX = max(MAP_FIRST * 16, min(sNow.viewX, (MAP_FIRST + MAP_SQUARES_W) * 16 - MAP_W));
    sNow.viewY = max(MAP_FIRST * 16, min(sNow.viewY, (MAP_FIRST + MAP_SQUARES_H) * 16 - MAP_H));
}

/* The view follows the player whenever the player's square changes. */
static void GatherMap(void)
{
    u8 region, x, y;
    bool known = Port_GetMapPosition(&region, &x, &y);

    if (sNow.mapSection != 0 && known == sNow.mapKnown
     && (!known || (region == sNow.mapRegion && x == sNow.mapX && y == sNow.mapY)))
        return;
    sNow.mapKnown = known;
    sNow.mapSection = gMapHeader.regionMapSectionId;
    if (!known)
        return;
    sNow.mapRegion = region;
    sNow.mapX = x;
    sNow.mapY = y;
    sNow.picked = FALSE;
    sNow.viewX = (MAP_FIRST + x) * 16 + 8 - MAP_W / 2;
    sNow.viewY = (MAP_FIRST + y) * 16 + 8 - MAP_H / 2;
    LimitMapView();
}

#define ZOOM_X (MAP_X + MAP_W - 28)
#define ZOOM_Y (MAP_Y + MAP_H - 28)

/* The map without its border is 192x144, from (24, 16) on, and its edge goes on
 * to the sides of the window. */
#define MAP_PART_X 24
#define MAP_PART_Y 16
#define MAP_PART_W 192
#define MAP_PART_H 144

/* A place of the window in the map's pixels, twice as many when enlarged. */
static int MapLeft(void)
{
    return sNow.zoom ? sNow.viewX : MAP_PART_X - (MAP_W - MAP_PART_W) / 2;
}

static int MapTop(void)
{
    return sNow.zoom ? sNow.viewY : MAP_PART_Y - (MAP_H - MAP_PART_H) / 2;
}

static void MapMark(const u8 *tiles, const u16 *palette, int x, int y)
{
    int size = sNow.zoom ? 16 : 8;

    DrawTiles(tiles, 2, 2, palette, MAP_X + (MAP_FIRST + x) * size + size / 2 - 8 - MapLeft(),
              MAP_Y + (MAP_FIRST + y) * size + size / 2 - 8 - MapTop(), 1);
}

static void DrawMap(void)
{
    static u32 icon[16 * 32 / 8];
    bool leaf = sNow.gender != MALE, pressed = sNow.pressed == SPOT_ZOOM;
    int scale = sNow.zoom ? 2 : 1, oy;

    Frame(MAP_X - 2, MAP_Y - 2, MAP_W + 4, MAP_H + 4);
    if (!sNow.mapKnown)
    {
        Fill(MAP_X, MAP_Y, MAP_W, MAP_H, PackRgb(22, 28, 38));
        TextIn(Ascii("This place is not on the map."), MAP_X, MAP_Y, MAP_W, MAP_H, FONT_NORMAL, 'c', &sWhite, 4);
        return;
    }
    UnpackMap(sNow.mapRegion);
    for (int x = 0; x < MAP_W; x++)
    {
        int mx = max(MAP_PART_X, min((x + MapLeft()) / scale, MAP_PART_X + MAP_PART_W - 1));
        const u16 *column = &sMapPicture[mx * CTR_GBA_HEIGHT];
        u16 *out = &sCanvas[(MAP_X + x) * SCREEN_H + SCREEN_H - 1 - MAP_Y];

        for (int y = 0; y < MAP_H; y++)
            *out-- = column[max(MAP_PART_Y, min((y + MapTop()) / scale, MAP_PART_Y + MAP_PART_H - 1))];
    }
    ClipTo(MAP_X, MAP_Y, MAP_W, MAP_H);
    if (Unpack(Port_MapGraphic(leaf ? PORT_MAP_LEAF : PORT_MAP_RED), icon, sizeof(icon)))
        MapMark((const u8 *)icon, Port_MapGraphic(leaf ? PORT_MAP_LEAF_PALETTE : PORT_MAP_RED_PALETTE), sNow.mapX, sNow.mapY);
    if (sNow.picked && Unpack(Port_MapGraphic(PORT_MAP_CURSOR), icon, sizeof(icon)))
        MapMark((const u8 *)icon, Port_MapGraphic(PORT_MAP_CURSOR_PALETTE), sNow.pickX, sNow.pickY);
    ClipOff();
    oy = Plate(ZOOM_X, ZOOM_Y, 24, 24, sNow.zoom || pressed ? sEmerald : sLight,
               pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    DrawIcon(sNow.zoom ? sArtZoomOut : sArtZoomIn, 2, sArtPalette, ZOOM_X + 12, oy + 12, false);
}

/* A tap on a place marks it and shows its name; elsewhere it takes that back. */
static void TapMap(int x, int y)
{
    int size = sNow.zoom ? 16 : 8, section;

    x = (x - MAP_X + MapLeft()) / size - MAP_FIRST;
    y = (y - MAP_Y + MapTop()) / size - MAP_FIRST;
    section = Port_GetMapSectionAt(sNow.mapRegion, x, y);
    sNow.picked = section != MAPSEC_NONE;
    sNow.pickX = sNow.picked ? x : 0;
    sNow.pickY = sNow.picked ? y : 0;
    sNow.mapSection = sNow.picked ? section : gMapHeader.regionMapSectionId;
}

/* ── The area's wild Pokemon ──────────────────────────────────────────────── */

static const u8 *Number(const char *format, unsigned a, unsigned b);

/* What can be met how, and the chance of each place in the game's tables
 * (ENCOUNTER_CHANCE_..., which add up to the place's). */
enum { WILD_GRASS, WILD_SURF, WILD_ROCKS, WILD_OLD_ROD, WILD_GOOD_ROD, WILD_SUPER_ROD, WILD_METHODS };
static const struct { const char *name; u8 first, count, percent[12]; } sWildMethods[WILD_METHODS] = {
    { "GRASS OR CAVE", 0, 12, { 20, 20, 10, 10, 10, 10, 5, 5, 4, 4, 1, 1 } },
    { "SURFING", 0, 5, { 60, 30, 5, 4, 1 } },
    { "ROCK SMASH", 0, 5, { 60, 30, 5, 4, 1 } },
    { "OLD ROD", 0, 2, { 70, 30 } },
    { "GOOD ROD", 2, 3, { 60, 20, 20 } },
    { "SUPER ROD", 5, 5, { 40, 40, 15, 4, 1 } },
};

/* The species of one method, the likeliest first. */
static int WildSpecies(const struct WildPokemonHeader *header, int method, struct WildShown *rows)
{
    const struct WildPokemonInfo *info = method == WILD_GRASS ? header->landMonsInfo : method == WILD_SURF ? header->waterMonsInfo
                                       : method == WILD_ROCKS ? header->rockSmashMonsInfo : header->fishingMonsInfo;
    int count = 0;

    for (int i = 0; info != NULL && i < sWildMethods[method].count; i++)
    {
        const struct WildPokemon *wild = &info->wildPokemon[sWildMethods[method].first + i];
        int low = min(wild->minLevel, wild->maxLevel), high = max(wild->minLevel, wild->maxLevel), at = 0;
        struct WildShown row;

        while (at < count && rows[at].species != wild->species)
            at++;
        if (at == count)
        {
            rows[count++] = (struct WildShown){ .species = wild->species, .min = low, .max = high };
            rows[at].seen = GetSetPokedexFlag(SpeciesToNationalPokedexNum(wild->species), FLAG_GET_SEEN) != 0;
        }
        rows[at].min = min(rows[at].min, low);
        rows[at].max = max(rows[at].max, high);
        rows[at].percent += sWildMethods[method].percent[i];
        for (row = rows[at]; at > 0 && rows[at - 1].percent < row.percent; at--)
            rows[at] = rows[at - 1];
        rows[at] = row;
    }
    return count;
}

static void GatherWild(void)
{
    struct WildShown rows[12];
    int header, pages = 0;

    sNow.repel = Port_Extra(EXTRA_REPEL_STEPS) ? VarGet(VAR_REPEL_STEP_COUNT) : 0;
    if (!Port_Extra(EXTRA_WILD_LIST))
        sNow.wild = FALSE;
    if (!sNow.wild)
        return;
    header = Port_WildHeader();
    for (int pass = 0; pass < 2; pass++)
    {
        int wanted = sNow.wildPage;

        /* First how many pages there are, then the one that is shown. */
        if (pass == 1 && wanted >= pages)
            wanted = sNow.wildPage = 0;
        sNow.wildPages = pages;
        sNow.wildCount = 0;
        pages = 0;
        memset(sNow.wildRows, 0, sizeof(sNow.wildRows));
        for (int i = 0; i < WILD_METHODS && header != 0xFFFF; i++)
        {
            int count = WildSpecies(&gWildMonHeaders[header], i, rows);

            for (int first = 0; first < count; first += WILD_ROWS)
                if (pages++ == wanted)
                {
                    sNow.wildMethod = i;
                    sNow.wildCount = min(count - first, WILD_ROWS);
                    memcpy(sNow.wildRows, rows + first, sNow.wildCount * sizeof(rows[0]));
                }
        }
    }
}

#define WILD_X     (MAP_X - 2)
#define WILD_W     (MAP_W + 4)
#define WILD_ROW_Y (AREA_Y + 26)
#define WILD_ROW_H 22

static void DrawWild(void)
{
    int oy = Plate(WILD_X, AREA_Y, WILD_W, AREA_H, sCream, PLATE_STATE_NORMAL);

    if (sNow.wildPages == 0)
    {
        TextIn(Ascii("No wild POK~MON here."), WILD_X, oy, WILD_W, AREA_H, FONT_NORMAL, 'c', &sGrey, 6);
        return;
    }
    oy = Plate(WILD_X + 4, AREA_Y + 4, WILD_W - 8, 18, sEmerald, sNow.pressed == SPOT_WILD ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii(sWildMethods[sNow.wildMethod].name), WILD_X + 4, oy, WILD_W - 8, 18, FONT_SMALL, 'l', &sWhite, 6);
    TextRight(WILD_X + WILD_W - 12, oy + 3, Number("%u/%u", sNow.wildPage + 1, sNow.wildPages), FONT_SMALL, &sWhite);
    for (int i = 0; i < sNow.wildCount; i++)
    {
        const struct WildShown *row = &sNow.wildRows[i];
        int y = WILD_ROW_Y + i * WILD_ROW_H;

        if (i > 0)
            Fill(WILD_X + 8, y, WILD_W - 16, 1, RULE);
        if (row->seen)
        {
            /* The body of the icon fills the row. */
            ClipTo(WILD_X + 6, y, 32, WILD_ROW_H);
            DrawIcon(GetMonIconPtr(row->species, 0, 0), 4, gMonIconPalettes[gMonIconPaletteIndices[row->species]],
                     WILD_X + 22, y + WILD_ROW_H / 2 - 2, false);
            ClipOff();
        }
        TextIn(row->seen ? gSpeciesNames[row->species] : Ascii("???"), WILD_X + 42, y, 100, WILD_ROW_H, FONT_NORMAL, 'l',
               row->seen ? &sInk : &sGrey, 0);
        TextIn(row->min == row->max ? Number("Lv%u", row->min, 0) : Number("Lv%u-%u", row->min, row->max), WILD_X + 140, y, 64,
               WILD_ROW_H, FONT_NORMAL, 'l', &sInk, 0);
        TextIn(Number("%u%%", row->percent, 0), WILD_X + 200, y, WILD_W - 210, WILD_ROW_H, FONT_NORMAL, 'r', &sGreen, 0);
    }
}

/* ── Trainer card ─────────────────────────────────────────────────────────── */

static void GatherTrainer(void)
{
    /* Counting the Pokédex looks at every species, so not each time. */
    static u32 counted;

    CopyName(sNow.name, gSaveBlock2Ptr->playerName, sizeof(sNow.name));
    sNow.trainerId = gSaveBlock2Ptr->playerTrainerId[0] | (gSaveBlock2Ptr->playerTrainerId[1] << 8);
    sNow.hours = gSaveBlock2Ptr->playTimeHours;
    sNow.minutes = gSaveBlock2Ptr->playTimeMinutes;
    sNow.money = GetMoney(&gSaveBlock1Ptr->money);
    sNow.place = gMapHeader.regionMapSectionId;
    sNow.hallOfFame = GetGameStat(GAME_STAT_ENTERED_HOF) ? GetGameStat(GAME_STAT_FIRST_HOF_PLAY_TIME) : 0;
    sNow.linkWins = min(GetGameStat(GAME_STAT_LINK_BATTLE_WINS), 9999);
    sNow.linkLosses = min(GetGameStat(GAME_STAT_LINK_BATTLE_LOSSES), 9999);
    sNow.trades = min(GetGameStat(GAME_STAT_POKEMON_TRADES), 0xFFFF);
    sNow.badges = 0;
    for (int i = 0; i < NUM_BADGES; i++)
        sNow.badges |= FlagGet(FLAG_BADGE01_GET + i) << i;
    if (sNow.hasPokedex && sStep - counted > 60)
    {
        bool national = IsNationalPokedexEnabled();

        counted = sStep;
        sNow.seen = national ? GetNationalPokedexCount(FLAG_GET_SEEN) : GetKantoPokedexCount(FLAG_GET_SEEN);
        sNow.caught = national ? GetNationalPokedexCount(FLAG_GET_CAUGHT) : GetKantoPokedexCount(FLAG_GET_CAUGHT);
    }
}

static void DrawTrainerPicture(int x, int y)
{
    static u32 picture[64 * 64 / 8], palette[16 / 2];
    int pic = sNow.gender == MALE ? TRAINER_PIC_RED : TRAINER_PIC_LEAF;

    if (Unpack(gTrainerFrontPicTable[pic].data, picture, sizeof(picture))
     && Unpack(gTrainerFrontPicPaletteTable[pic].data, palette, sizeof(palette)))
        DrawTiles((const u8 *)picture, 8, 8, (const u16 *)palette, x, y, 1);
}

/* A label and its value on the card, with a rule above all but the first. */
static void CardRow(int row, int oy, const char *label, const u8 *value)
{
    int y = oy + 6 + row * 22;

    if (row > 0)
        Fill(AREA_X + 8, y - 1, AREA_W - 112, 1, RULE);
    /* The value first: it may be in Ascii's buffer, which the label takes. */
    TextIn(value, AREA_X + 10, y, AREA_W - 118, 20, Fit(value, 110), 'r', &sInk, 0);
    TextIn(Ascii(label), AREA_X + 10, y, 120, 20, FONT_SMALL, 'l', &sGrey, 0);
}

static const u8 *Number(const char *format, unsigned a, unsigned b)
{
    char text[24];

    snprintf(text, sizeof(text), format, a, b);
    return Ascii(text);
}

static void DrawCard(void)
{
    static u32 badges[16 * 128 / 8];
    int oy = PlateEx(AREA_X, AREA_Y, AREA_W, 120, sCardGreen, PLATE_STATE_NORMAL, AREA_W - 92, 25), row = 0;
    bool pressed = sNow.pressed == SPOT_FLIP;
    u16 dim[16];

    if (!sNow.cardBack)
    {
        CardRow(row++, oy, "NAME", sNow.name);
        CardRow(row++, oy, "ID No.", Number("%05u", sNow.trainerId, 0));
        CardRow(row++, oy, "MONEY", Number("$%u", sNow.money, 0));
        if (sNow.hasPokedex)
            CardRow(row++, oy, "POK~DEX", Number("%u", sNow.caught, 0));
        CardRow(row++, oy, "TIME", Number("%u:%02u", sNow.hours, sNow.minutes));
    }
    else
    {
        CardRow(row++, oy, "HALL OF FAME DEBUT", sNow.hallOfFame == 0 ? Ascii("---")
                : Number("%u:%02u", sNow.hallOfFame >> 16, (sNow.hallOfFame >> 8) & 0xFF));
        CardRow(row++, oy, "LINK BATTLES", Number("%u-%u", sNow.linkWins, sNow.linkLosses));
        CardRow(row++, oy, "POK~MON TRADES", Number("%u", sNow.trades, 0));
    }
    DrawTrainerPicture(AREA_X + AREA_W - 80, oy + 28);

    /* The badges: the ones not won as dim shapes. They are one picture, 16
     * tiles wide; each is 2x2 tiles. */
    oy = Plate(AREA_X, AREA_Y + 124, AREA_W - 70, 40, sLight, PLATE_STATE_NORMAL);
    for (int i = 0; i < 16; i++)
        dim[i] = RGB(22, 24, 23);
    for (int i = 0; i < NUM_BADGES && Unpack(Port_BadgeTiles(), badges, sizeof(badges)); i++)
        for (int t = 0; t < 4; t++)
            DrawTiles((const u8 *)badges + ((t >> 1) * 16 + i * 2 + (t & 1)) * 32, 1, 1,
                      sNow.badges & (1 << i) ? Port_BadgePalette() : dim,
                      AREA_X + 10 + i * 29 + (t & 1) * 8, oy + 12 + (t >> 1) * 8, 1);
    oy = Plate(AREA_X + AREA_W - 66, AREA_Y + 124, 66, 40, pressed ? sEmerald : sSlate,
               pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii("FLIP"), AREA_X + AREA_W - 66, oy, 66, 40, FONT_NORMAL, 'c', &sWhite, 6);
}

/* ── Save ─────────────────────────────────────────────────────────────────── */

#define SAVE_BUTTON_W 64
#define SAVE_ASK_W    (AREA_W - 2 * SAVE_BUTTON_W - 6)
#define SAVE_ASK_Y    (AREA_Y + 134)
#define SAVE_ASK_H    (AREA_H - 134)

static void SaveRow(int row, int oy, const char *label, const u8 *value)
{
    int y = oy + 4 + row * 17;

    TextIn(value, AREA_X + 94, y, AREA_W - 114, 17, FONT_SMALL, 'r', &sInk, 0);
    TextIn(Ascii(label), AREA_X + 94, y, 100, 17, FONT_SMALL, 'l', &sGrey, 0);
}

static void SaveButton(int x, const char *label, Rgb color, bool on, bool pressed)
{
    int oy = Plate(x, SAVE_ASK_Y, SAVE_BUTTON_W, SAVE_ASK_H, !on ? sOffGrey : pressed ? sEmerald : color,
                   pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);

    TextIn(Ascii(label), x, oy, SAVE_BUTTON_W, SAVE_ASK_H, FONT_NORMAL, 'c', &sWhite, 4);
}

static void DrawSave(void)
{
    int oy, badges = 0, row = 0, w = (AREA_W - 12) / PARTY_SIZE;
    u8 place[64];

    oy = PlateEx(AREA_X, AREA_Y, 80, 92, sEmerald, PLATE_STATE_NORMAL, 68, 15);
    DrawTrainerPicture(AREA_X + 4, oy + 14);
    oy = PlateEx(AREA_X + 84, AREA_Y, AREA_W - 84, 92, sCream, PLATE_STATE_NORMAL, AREA_W - 94, 30);
    GetMapNameGeneric(place, sNow.place);
    SaveRow(row++, oy, "AREA", place);
    SaveRow(row++, oy, "PLAYER", sNow.name);
    for (int i = 0; i < NUM_BADGES; i++)
        badges += (sNow.badges >> i) & 1;
    SaveRow(row++, oy, "BADGES", Number("%u", badges, 0));
    if (sNow.hasPokedex)
        SaveRow(row++, oy, "POK~DEX", Number("%u", sNow.caught, 0));
    SaveRow(row++, oy, "TIME", Number("%u:%02u", sNow.hours, sNow.minutes));

    oy = Plate(AREA_X, AREA_Y + 95, AREA_W, 36, sLight, PLATE_STATE_NORMAL);
    for (int i = 0; i < PARTY_SIZE; i++)
        if (sNow.mons[i].species != SPECIES_NONE)
            DrawIcon(GetMonIconPtr(sNow.mons[i].species, sNow.mons[i].personality, 0), 4,
                     gMonIconPalettes[gMonIconPaletteIndices[sNow.mons[i].species]],
                     AREA_X + 6 + i * w + w / 2, oy + 17, IsFainted(&sNow.mons[i]));

    oy = Plate(AREA_X, SAVE_ASK_Y, SAVE_ASK_W, SAVE_ASK_H, sCream, PLATE_STATE_NORMAL);
    Text(AREA_X + 8, oy + 2, Ascii(sNow.canSave ? "Would you like to" : "You can't save"), FONT_NORMAL, &sInk);
    Text(AREA_X + 8, oy + 15, Ascii(sNow.canSave ? "save the game?" : "the game here."), FONT_NORMAL, &sInk);
    SaveButton(AREA_X + SAVE_ASK_W + 3, "YES", sEmerald, sNow.free && sNow.canSave, sNow.pressed == SPOT_YES);
    SaveButton(AREA_X + SAVE_ASK_W + 6 + SAVE_BUTTON_W, "NO", sCancelGrey, true, sNow.pressed == SPOT_CANCEL);
}

/* ── Options ──────────────────────────────────────────────────────────────── */

enum { OPT_TEXT_SPEED, OPT_SCENE, OPT_STYLE, OPT_SOUND, OPT_BUTTONS, OPT_FRAME, OPT_COUNT, OPT_LOG = OPT_COUNT, OPT_EXTRA };
static const u8 sOptionValues[OPT_COUNT] = { 3, 2, 2, 2, 3, 10 };

/* The rows in groups, one or two to a tab. OPT_EXTRA + one of port_extras.h is
 * a setting of the port's own. */
#define OPTION_ROWS 5
#define EXTRA(name) (OPT_EXTRA + EXTRA_##name)
static const struct { const char *name; u8 tab, count, rows[OPTION_ROWS]; } sOptionGroups[] = {
    { "INTERFACE", 0, 4, { OPT_TEXT_SPEED, OPT_FRAME, OPT_BUTTONS, OPT_SOUND } },
    { "SYSTEM", 0, 1, { OPT_LOG } },
    { "SCENE", 1, 2, { OPT_SCENE, OPT_STYLE } },
    { "WORLD", 2, 5, { EXTRA(DAY_NIGHT), EXTRA(CLOCK_SPEED), EXTRA(RUN_INDOORS), EXTRA(FIELD_HMS), EXTRA(REPEL_PROMPT) } },
    { "PLAY", 2, 5, { EXTRA(SPEED), EXTRA(INFINITE_TMS), EXTRA(EXP_CATCH), EXTRA(EXP_SHARE), EXTRA(TRADE_EVO) } },
    { "POK~MON", 2, 5, { EXTRA(VISIBLE_WILD), EXTRA(WILD_LIST), EXTRA(REPEL_STEPS), EXTRA(IVS_EVS), EXTRA(MOVE_SPLIT) } },
    { "WILD", 3, 4, { EXTRA(ENCOUNTER_RATE), EXTRA(SHINY_ODDS), EXTRA(ALWAYS_CATCH), EXTRA(INSTANT_VICTORY) } },
    { "ITEMS", 3, 5, { EXTRA(GIVE_POCKET), EXTRA(GIVE_ITEM), EXTRA(GIVE_COUNT), EXTRA(GIVE), EXTRA(INFINITE_MONEY) } },
    { "MORE", 3, 5, { EXTRA(HEAL), EXTRA(FAST_EGGS), EXTRA(DEX_KANTO), EXTRA(DEX_NATIONAL), EXTRA(DEX_FULL) } },
};
#define OPTION_TABS   4
#define OPTION_TAB_W  ((AREA_W - 2 * (OPTION_TABS - 1)) / OPTION_TABS)
#define OPTION_GROUP_Y (AREA_Y + 20)
#define OPTION_PANEL_Y (AREA_Y + 38)
#define OPTION_PANEL_H (AREA_H - 38)
#define OPTION_H       ((OPTION_PANEL_H - 4) / 6)
#define OPTION_RIGHT   (AREA_X + AREA_W - 8)
/* The width of the halves of OFF | ON. */
#define TOGGLE_W       30

static void GatherOptions(void)
{
    sNow.options[OPT_TEXT_SPEED] = gSaveBlock2Ptr->optionsTextSpeed;
    sNow.options[OPT_SCENE] = gSaveBlock2Ptr->optionsBattleSceneOff;
    sNow.options[OPT_STYLE] = gSaveBlock2Ptr->optionsBattleStyle;
    sNow.options[OPT_SOUND] = gSaveBlock2Ptr->optionsSound;
    sNow.options[OPT_BUTTONS] = gSaveBlock2Ptr->optionsButtonMode;
    sNow.options[OPT_FRAME] = gSaveBlock2Ptr->optionsWindowFrameType;
    for (int i = 0; i < EXTRA_COUNT; i++)
        sNow.extras[i] = Port_Extra(i);
}

/* What the game's option menu does with its choices when it closes. */
static void ChangeOption(int option, int by)
{
    int value;

    if (option >= OPT_EXTRA)
    {
        int extra = option - OPT_EXTRA, count = Extras_Count(extra);

        Extras_Set(extra, (sNow.extras[extra] + by + count) % count);
        GatherOptions();
        return;
    }
    value = (sNow.options[option] + by + sOptionValues[option]) % sOptionValues[option];
    switch (option)
    {
    case OPT_TEXT_SPEED: gSaveBlock2Ptr->optionsTextSpeed = value; break;
    case OPT_SCENE:      gSaveBlock2Ptr->optionsBattleSceneOff = value; break;
    case OPT_STYLE:      gSaveBlock2Ptr->optionsBattleStyle = value; break;
    case OPT_SOUND:
        gSaveBlock2Ptr->optionsSound = value;
        SetPokemonCryStereo(value);
        break;
    case OPT_BUTTONS:    gSaveBlock2Ptr->optionsButtonMode = value; break;
    case OPT_FRAME:      gSaveBlock2Ptr->optionsWindowFrameType = value; break;
    }
    GatherOptions();
}

static const u8 *OptionValue(int option)
{
    static const char *const values[][3] = {
        { "SLOW", "MID", "FAST" }, { "ON", "OFF" }, { "SHIFT", "SET" }, { "MONO", "STEREO" }, { "HELP", "LR", "L=A" }
    };

    if (option == OPT_LOG)
        return Ascii("SHOW");
    if (option == EXTRA(GIVE_ITEM))
        return Extras_ItemName();
    if (option >= OPT_EXTRA)
        return Ascii(Extras_Value(option - OPT_EXTRA));
    if (option == OPT_FRAME)
        return Number("TYPE%u", sNow.options[option] + 1, 0);
    return Ascii(values[option][sNow.options[option] % sOptionValues[option]]);
}

/* Whether a row is a button, and not a choice. */
static bool OptionIsButton(int option)
{
    return option == OPT_LOG || (option >= OPT_EXTRA && Extras_IsAction(option - OPT_EXTRA));
}

/* Whether a row is OFF | ON, and then which. */
static bool OptionIsSwitch(int option)
{
    return option == OPT_SCENE || (option >= OPT_EXTRA && Extras_IsSwitch(option - OPT_EXTRA));
}

static bool OptionIsOn(int option)
{
    return option == OPT_SCENE ? sNow.options[option] == 0 : sNow.extras[option - OPT_EXTRA] != 0;
}

/* Where a row's control starts. */
static int OptionLeft(int option)
{
    if (OptionIsSwitch(option))
        return OPTION_RIGHT - 2 * TOGGLE_W - 2;
    return OPTION_RIGHT - Width(OptionValue(option), FONT_SMALL) - (OptionIsButton(option) ? 14 : 22);
}

static int OptionTabGroup(int tab, int place)
{
    for (int i = 0; i < (int)ARRAY_COUNT(sOptionGroups); i++)
        if (sOptionGroups[i].tab == tab && place-- == 0)
            return i;
    return -1;
}

static int OptionGroupCount(int tab)
{
    int count = 0;

    while (OptionTabGroup(tab, count) >= 0)
        count++;
    return count;
}

static void DrawOptions(void)
{
    static const char *const tabs[OPTION_TABS] = { "GENERAL", "BATTLE", "EXTRAS", "CHEATS" };
    static const char *const names[] = {
        "TEXT SPEED", "BATTLE SCENE", "BATTLE STYLE", "SOUND", "BUTTON MODE", "FRAME", "LOG AND TIMINGS"
    };
    int tab = sOptionGroups[sNow.optionGroup].tab, count = OptionGroupCount(tab), oy;

    for (int i = 0; i < OPTION_TABS; i++)
    {
        int x = AREA_X + i * (OPTION_TAB_W + 2);
        bool pressed = sNow.pressed == SPOT_TAB + i, live = i == tab || pressed;

        oy = Plate(x, AREA_Y, OPTION_TAB_W, 18, live ? sEmerald : sLight, pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii(tabs[i]), x, oy, OPTION_TAB_W, 18, FONT_SMALL, 'c', live ? &sWhite : &sInk, 3);
    }
    for (int i = 0; i < count; i++)
    {
        int w = (AREA_W - 2 * (count - 1)) / count, x = AREA_X + i * (w + 2), group = OptionTabGroup(tab, i);
        bool pressed = sNow.pressed == SPOT_GROUP + i, live = group == sNow.optionGroup || pressed;

        oy = Plate(x, OPTION_GROUP_Y, w, 15, live ? sWildOff : sGroupOff, pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii(sOptionGroups[group].name), x, oy, w, 15, FONT_SMALL, 'c', live ? &sWhite : &sInk, 3);
    }
    Plate(AREA_X, OPTION_PANEL_Y, AREA_W, OPTION_PANEL_H, sCream, PLATE_STATE_NORMAL);
    for (int i = 0; i < sOptionGroups[sNow.optionGroup].count; i++)
    {
        int option = sOptionGroups[sNow.optionGroup].rows[i], y = OPTION_PANEL_Y + 2 + i * OPTION_H, left = OptionLeft(option);
        bool pressed = sNow.pressed == SPOT_OPTION + i;

        if (i > 0)
            Fill(AREA_X + 8, y, AREA_W - 16, 1, RULE);
        if (pressed)
            Fill(AREA_X + 4, y + 1, AREA_W - 8, OPTION_H - 1, PackRgb(sGroupOff.r, sGroupOff.g, sGroupOff.b));
        if (OptionIsSwitch(option))
        {
            for (int j = 0; j < 2; j++)
            {
                int x = left + j * (TOGGLE_W + 2);
                bool chosen = (j != 0) == OptionIsOn(option);

                oy = chosen ? Plate(x, y + 2, TOGGLE_W, OPTION_H - 4, sEmerald, PLATE_STATE_NORMAL) : y + 2;
                TextIn(Ascii(j == 0 ? "OFF" : "ON"), x, oy, TOGGLE_W, OPTION_H - 4, FONT_SMALL, 'c', chosen ? &sWhite : &sGrey, 0);
            }
        }
        else if (OptionIsButton(option))
        {
            oy = Plate(left, y + 2, OPTION_RIGHT - left, OPTION_H - 4, pressed ? sEmerald : sSlate,
                       pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
            TextIn(OptionValue(option), left, oy, OPTION_RIGHT - left, OPTION_H - 4, FONT_SMALL, 'c', &sWhite, 0);
        }
        else
        {
            TextIn(OptionValue(option), left, y, OPTION_RIGHT - left, OPTION_H, FONT_SMALL, 'c', &sGreen, 0);
            Arrow(left + 1, y + OPTION_H / 2 - 3, -1, sGreen.ink);
            Arrow(OPTION_RIGHT - 5, y + OPTION_H / 2 - 3, 1, sGreen.ink);
        }
        TextIn(Ascii(option >= OPT_EXTRA ? Extras_Name(option - OPT_EXTRA) : names[option]), AREA_X + 2, y, left - AREA_X - 4, OPTION_H, FONT_SMALL, 'l', &sInk, 6);
    }
}

static bool Inside(int x, int y, int left, int top, int w, int h)
{
    return x >= left && x < left + w && y >= top && y < top + h;
}

#include "3ds_bottom_battle.inc"

/* ── Header, dock and the game's window ───────────────────────────────────── */

static bool DockButtonOn(int page)
{
    if (page == PAGE_POKEDEX)
        return sNow.hasPokedex && sNow.seen != 0 && (sNow.free || sNow.window);
    return true;
}

static void DrawDock(void)
{
    for (int i = 0; i < PAGE_COUNT; i++)
    {
        static const u16 items[PAGE_COUNT] = {
            ITEM_TOWN_MAP, ITEM_NONE, ITEM_POKE_BALL, ITEM_BERRY_POUCH, ITEM_CONTEST_PASS, ITEM_LETTER, ITEM_TEACHY_TV
        };
        int x = (SCREEN_W - PAGE_COUNT * (DOCK_W + DOCK_GAP) + DOCK_GAP) / 2 + i * (DOCK_W + DOCK_GAP);
        bool on = DockButtonOn(i), pressed = sNow.pressed == SPOT_DOCK + i;
        int oy = Plate(x, DOCK_TOP, DOCK_W, DOCK_H, !on ? sOffGrey : pressed || i == sNow.page ? sEmerald : sLight,
                       pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);

        if (i == PAGE_POKEDEX)
            DrawIcon(sArtPokedex, 3, sArtPalette, x + DOCK_W / 2, oy + DOCK_H / 2, !on);
        else
            DrawItem(items[i], x + DOCK_W / 2, oy + DOCK_H / 2, 1, !on);
    }
}

static void DrawHeader(void)
{
    static const char *const names[PAGE_COUNT] = { "MAP", "POK~DEX", "POK~MON", "BAG", "TRAINER CARD", "SAVE", "OPTION" };
    const u8 *art = sNow.minute < 6 * 60 || sNow.minute >= 20 * 60 ? sArtMoon : sNow.minute >= 17 * 60 ? sArtStar : sArtSun;
    int held = sNow.pressed >= SPOT_DOCK && sNow.pressed < SPOT_DOCK + PAGE_COUNT ? sNow.pressed - SPOT_DOCK : -1, oy;
    bool item = sNow.registered != ITEM_NONE, on = sNow.run && sNow.hasShoes;
    u16 greys[16];
    u8 place[64];

    /* The registered item, which the console's Y uses. */
    oy = Plate(ITEM_X, HEAD_Y, TILE_W, HEAD_H, !item ? sOffGrey : sNow.pressed == SPOT_ITEM ? sEmerald : sYGreen,
               sNow.pressed == SPOT_ITEM ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    if (item)
        DrawItem(sNow.registered, ITEM_X + 16, oy + HEAD_H / 2, 1, false);
    GreyPalette(sArtPalette, greys);
    ClipTo(0, HEAD_Y - 3, 13, 11);
    DrawTiles(sArtBadgeY, 2, 2, item ? sArtPalette : greys, 0, HEAD_Y - 3, 1);
    ClipOff();

    /* The title; while a button of the dock is held, where it leads. */
    if (held >= 0)
    {
        oy = Plate(TITLE_X, HEAD_Y, TITLE_W, HEAD_H, sEmerald, PLATE_STATE_NORMAL);
        TextIn(Ascii(names[held]), TITLE_X, oy, TITLE_W, HEAD_H, FONT_NORMAL, 'c', &sWhite, 6);
    }
    else
    {
        oy = PlateEx(TITLE_X, HEAD_Y, TITLE_W, HEAD_H, sLight, PLATE_STATE_NORMAL, TITLE_W - 10, 30);
        if (sNow.page == PAGE_MAP && sNow.wild && !sNow.window)
            StringCopy(place, Ascii("WILD POK~MON"));
        else if (sNow.page == PAGE_MAP && !sNow.window)
            GetMapNameGeneric(place, sNow.mapSection);
        else
            StringCopy(place, Ascii(names[sNow.page]));
        TextIn(place, TITLE_X, oy, TITLE_W - (sNow.repel != 0 ? 56 : 8), HEAD_H, FONT_NORMAL, 'l', &sInk, 7);
        if (sNow.repel != 0)
        {
            /* The steps that the Repel still has. */
            oy = Plate(TITLE_X + TITLE_W - 54, HEAD_Y, 54, HEAD_H, sLight, PLATE_STATE_NORMAL);
            DrawItem(ITEM_REPEL, TITLE_X + TITLE_W - 42, oy + HEAD_H / 2, 1, false);
            TextIn(Number("%u", sNow.repel, 0), TITLE_X + TITLE_W - 30, oy, 26, HEAD_H, FONT_NORMAL, 'c', &sGreen, 0);
        }
    }

    oy = Plate(CLOCK_X, HEAD_Y, CLOCK_W, HEAD_H, sLight, PLATE_STATE_NORMAL);
    DrawIcon(art, 2, sArtPalette2, CLOCK_X + 11, oy + HEAD_H / 2, false);
    TextIn(Number("%02u:%02u", sNow.minute / 60, sNow.minute % 60), CLOCK_X + 21, oy, CLOCK_W - 21, HEAD_H, FONT_NORMAL, 'l', &sInk, 0);

    oy = Plate(RUN_X, HEAD_Y, TILE_W, HEAD_H, !sNow.hasShoes ? sOffGrey : on || sNow.pressed == SPOT_RUN ? sEmerald : sLight,
               sNow.pressed == SPOT_RUN ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    DrawIcon(on ? sArtShoeOn : sArtShoeOff, 3, sArtPalette, RUN_X + TILE_W / 2, oy + HEAD_H / 2, !sNow.hasShoes);
    if (on)
        Fill(RUN_X + TILE_W - 6, oy + 3, 2, 2, PackRgb(64, 232, 96));
}

static void DrawWelcome(void)
{
    int oy = Plate(50, 60, 220, 92, sLight, PLATE_STATE_NORMAL);

    TextIn(Ascii("Pok~mon FireRed"), 50, oy + 8, 220, 20, FONT_NORMAL, 'c', &sGreen, 4);
    TextIn(Ascii("on the Nintendo 3DS"), 50, oy + 26, 220, 18, FONT_NORMAL, 'c', &sInk, 4);
    TextIn(Ascii("Made from pokefirered by pret"), 50, oy + 52, 220, 14, FONT_SMALL, 'c', &sGrey, 4);
    TextIn(Ascii("and Emerald 3DS by Zallax"), 50, oy + 66, 220, 14, FONT_SMALL, 'c', &sGrey, 4);
    oy = Plate(125, DOCK_TOP, 70, DOCK_H, sLight, sNow.pressed == SPOT_LOG ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii("LOG"), 125, oy, 70, DOCK_H, FONT_NORMAL, 'c', &sInk, 4);
}

static void DrawAll(void)
{
    static bool built;

    if (!built)
    {
        BuildPhi();
        built = true;
    }
    ClipOff();
    memcpy(sCanvas, sBackdrop, sizeof(sCanvas));
    if (!sNow.playing)
    {
        DrawWelcome();
        return;
    }
    if (sNow.battle.on)
    {
        DrawBattle();
        return;
    }
    if (sNow.window)
        Frame(WINDOW_X - 2, WINDOW_Y - 2, CTR_GBA_WIDTH + 4, CTR_GBA_HEIGHT + 4);
    else
        switch (sNow.page)
        {
        case PAGE_MAP:    if (sNow.wild) DrawWild(); else DrawMap(); break;
        case PAGE_PARTY:  DrawParty();   break;
        case PAGE_BAG:    DrawBag();     break;
        case PAGE_CARD:   DrawCard();    break;
        case PAGE_SAVE:   DrawSave();    break;
        case PAGE_OPTION: DrawOptions(); break;
        }
    DrawHeader();
    DrawDock();
}

/* ── Requests to the game (compat/port_touch.h) ───────────────────────────── */

/* The START menu's own numbers for its entries (enum StartMenuOption). */
enum { OPTION_NONE = -1, OPTION_POKEDEX, OPTION_POKEMON, OPTION_BAG, OPTION_PLAYER, OPTION_SAVE };

/* A request waits until the player has finished a step, and no longer: it must
 * not go off when a conversation ends. */
#define REQUEST_STEPS 40
/* The game asks for requests only between two steps of the player. */
#define FREE_STEPS    20

static struct { int option; int pocket, index; u32 until; } sRequest = { .option = OPTION_NONE };
static u32 sLastAsked;       /* the step the game last could take a request */
static bool sOpenedByTouch;  /* the START menu that is or was last open */
static u8 sTappedMon;

/* The top screen keeps the world from when a tap opens the START menu until the
 * player walks again. In between, a screen of the game's is shown here. */
enum { TOP_LIVE, TOP_ASKED, TOP_HELD };
static struct
{
    int state;
    MainCallback field;  /* what runs when the world is shown */
    bool left;           /* another screen has run since */
    u32 since, quiet;
} sTop;

/* After YES on the save page: A for the game's own questions. The one about
 * another game's save starts on NO, so that isn't overwritten this way. */
static struct { bool on; u32 from; } sSaving;

static void Request(int option, int pocket, int index)
{
    if (!sNow.free)
        return;
    sRequest.option = option;
    sRequest.pocket = pocket;
    sRequest.index = index;
    sRequest.until = sStep + REQUEST_STEPS;
}

static void ReleaseTop(void)
{
    sTop.state = TOP_LIVE;
    if (sNow.page == PAGE_POKEDEX)
        sNow.page = PAGE_MAP;
}

bool8 Port_StartMenuWanted(bool8 startPressed)
{
    if (ArePlayerFieldControlsLocked())
        return startPressed;
    sLastAsked = sStep;
    if (sRequest.option != OPTION_NONE)
    {
        sOpenedByTouch = TRUE;
        if (sTop.state == TOP_LIVE)
        {
            sTop.state = TOP_ASKED;
            sTop.field = gMain.callback2;
            sTop.left = false;
            sTop.since = sTop.quiet = sStep;
        }
        return TRUE;
    }
    if (startPressed)
        sOpenedByTouch = FALSE;
    return startPressed;
}

/* Puts the bag's cursor on an item. The list shows six lines, the last of all
 * is CANCEL, and the cursor's line is not below the fourth unless the list
 * ends there. */
static void PresetBag(int pocket, int index)
{
    int lines, shown, scroll;
    u16 caseItem = pocket == POCKET_TM_CASE - 1 ? ITEM_TM_CASE
                 : pocket == POCKET_BERRY_POUCH - 1 ? ITEM_BERRY_POUCH : ITEM_NONE;

    if (caseItem != ITEM_NONE)
    {
        /* TMs and berries are inside a key item. */
        pocket = POCKET_KEY_ITEMS - 1;
        for (index = 0; index < gBagPockets[pocket].capacity; index++)
            if (BagGetItemIdByPocketPosition(pocket + 1, index) == caseItem)
                break;
        if (index == gBagPockets[pocket].capacity)
            index = 0;
    }
    for (lines = 1; lines <= gBagPockets[pocket].capacity; lines++)
        if (BagGetItemIdByPocketPosition(pocket + 1, lines - 1) == ITEM_NONE)
            break;
    shown = min(lines, 6);
    scroll = max(0, min(index - 3, lines - shown));
    gBagMenuState.pocket = pocket;
    gBagMenuState.cursorPos[pocket] = scroll;
    gBagMenuState.itemsAbove[pocket] = min(index, lines - 1) - scroll;
}

int Port_StartMenuTouched(const u8 *options, int count)
{
    int option = sRequest.option;

    sLastAsked = sStep;
    sTappedMon = 0;
    sRequest.option = OPTION_NONE;
    for (int i = 0; option != OPTION_NONE && i < count; i++)
    {
        if (options[i] != option)
            continue;
        if (option == OPTION_POKEMON)
            sTappedMon = sRequest.index;
        else if (option == OPTION_BAG && sRequest.pocket >= 0)
            PresetBag(sRequest.pocket, sRequest.index);
        if (option == OPTION_SAVE)
        {
            sSaving.on = true;
            sSaving.from = sStep;
        }
        else if (sTop.state == TOP_ASKED)
            sTop.state = TOP_HELD;
        sTop.since = sTop.quiet = sStep;
        return i;
    }
    return sOpenedByTouch ? PORT_START_MENU_CLOSE : PORT_START_MENU_NOTHING;
}

u8 Port_TappedMon(void)
{
    return sTappedMon;
}

bool8 Port_StartMenuWasTouched(void)
{
    return sOpenedByTouch;
}

void Port_BattleScreenOpens(void)
{
    /* Only a tap's: the game also opens these when a Pokemon has fainted. */
    if (!sAsk.screen || sTop.state != TOP_LIVE)
        return;
    sAsk.screen = false;
    sTop.state = TOP_HELD;
    sTop.field = gMain.callback2;
    sTop.left = false;
    sTop.since = sTop.quiet = sStep;
}

static void FollowTop(void)
{
    if (sTop.state == TOP_LIVE)
        return;
    if (gMain.callback2 != sTop.field)
    {
        sTop.left = true;
        sTop.quiet = sStep;
        return;
    }
    if (gPaletteFade.active)
        sTop.quiet = sStep;
    /* The save question is the field's own: the START menu is gone by then. */
    if (sTop.state == TOP_ASKED && sStep - sTop.since > 8 && sRequest.option == OPTION_NONE)
        ReleaseTop();
    /* Back in the field: the player walks, or a script runs on without a fade. */
    else if (sTop.left && (gMain.inBattle ? sStep - sTop.quiet > 1
                           : !ArePlayerFieldControlsLocked() || sStep - sTop.quiet > 30))
        ReleaseTop();
    else if (sStep - sTop.quiet > 120)
        ReleaseTop();
}

bool Bottom_HoldsTop(void)
{
    return sTop.state != TOP_LIVE;
}

bool Bottom_WantsPicture(void)
{
    return sTop.state == TOP_HELD && sTop.left && gMain.callback2 != sTop.field && sNow.window && !sNow.log && sEverDrawn;
}

void Bottom_TakePicture(const uint16_t *pixels)
{
    int top = sNow.battle.on ? BATTLE_WINDOW_Y : WINDOW_Y;

    for (int x = 0; x < CTR_GBA_WIDTH; x++)
    {
        const u16 *from = pixels + x;
        u16 *out = &sCanvas[(WINDOW_X + x) * SCREEN_H + SCREEN_H - 1 - top];

        for (int y = 0; y < CTR_GBA_HEIGHT; y++, from += CTR_GBA_WIDTH)
            *out-- = FromGba(*from);
    }
    CtrPlatform_ShowBottom(sCanvas, WINDOW_X, CTR_GBA_WIDTH);
}

/* ── The finger ───────────────────────────────────────────────────────────── */

/* More than this and a touch is a drag, not a tap. */
#define TAP_SLACK 6

static struct
{
    bool down, dragged;
    int startX, startY, x, y;
    int scrollX, scrollY; /* where the list or the map was */
    int held;             /* steps on the item to give */
    int spot;
} sFinger;

/* A dock button while one of the game's screens is open: B until it is closed,
 * then the page. */
static struct { bool on; int page; u32 until; } sLeaving;
static u32 sSelectUntil;

static int SpotAt(int x, int y)
{
    bool party = sNow.hasParty && sNow.mons[0].species != SPECIES_NONE;

    if (sNow.log)
        return SPOT_LOG;
    if (!sNow.playing)
        return Inside(x, y, 125, DOCK_Y, 70, SCREEN_H - DOCK_Y) ? SPOT_LOG : SPOT_NONE;
    if (sNow.battle.on)
        return BattleSpotAt(x, y);
    if (y >= DOCK_Y)
    {
        int page = min(x * PAGE_COUNT / SCREEN_W, PAGE_COUNT - 1);

        return DockButtonOn(page) ? SPOT_DOCK + page : SPOT_NONE;
    }
    if (sNow.window)
        return SPOT_NONE;
    if (y < AREA_Y)
    {
        if (x < TITLE_X)
            return sNow.registered != ITEM_NONE && sNow.free ? SPOT_ITEM : SPOT_NONE;
        if (x < TITLE_X + TITLE_W)
            return sNow.page == PAGE_MAP && Port_Extra(EXTRA_WILD_LIST) ? SPOT_TITLE : SPOT_NONE;
        return x >= RUN_X - 1 && sNow.hasShoes ? SPOT_RUN : SPOT_NONE;
    }
    switch (sNow.page)
    {
    case PAGE_MAP:
        if (sNow.wild)
            return Inside(x, y, WILD_X, AREA_Y, WILD_W, AREA_H) && sNow.wildPages > 1 ? SPOT_WILD : SPOT_NONE;
        if (Inside(x, y, ZOOM_X - 2, ZOOM_Y - 2, 28, 28) && sNow.mapKnown)
            return SPOT_ZOOM;
        return Inside(x, y, MAP_X, MAP_Y, MAP_W, MAP_H) && sNow.mapKnown ? SPOT_MAP : SPOT_NONE;
    case PAGE_PARTY:
        for (int i = 0; i < PARTY_SIZE; i++)
        {
            int left, top, w, h;

            MonPlate(i, &left, &top, &w, &h);
            if (Inside(x, y, left, top, w, h))
                return sNow.free && party && sNow.mons[i].species != SPECIES_NONE ? SPOT_MON + i : SPOT_NONE;
        }
        return Inside(x, y, AREA_X, AREA_Y + 134, PARTY_LEFT_W, 30) ? SPOT_CANCEL : SPOT_NONE;
    case PAGE_BAG:
        if (Inside(x, y, AREA_X, AREA_Y, BAG_LEFT_W, 24))
            return x < AREA_X + BAG_LEFT_W / 2 ? SPOT_POCKET_BACK : SPOT_POCKET_NEXT;
        if (Inside(x, y, LIST_X, AREA_Y + 3, LIST_W, LIST_H - 6))
        {
            int row = (y - AREA_Y - 3 + sNow.itemScroll) / ROW_H;

            return row < sNow.itemCount ? SPOT_ROW + row : SPOT_NONE;
        }
        return SPOT_NONE;
    case PAGE_CARD:
        return Inside(x, y, AREA_X + AREA_W - 66, AREA_Y + 124, 66, 40) ? SPOT_FLIP : SPOT_NONE;
    case PAGE_SAVE:
        if (y < SAVE_ASK_Y || x < AREA_X + SAVE_ASK_W + 2)
            return SPOT_NONE;
        if (x >= AREA_X + SAVE_ASK_W + 5 + SAVE_BUTTON_W)
            return SPOT_CANCEL;
        return sNow.free && sNow.canSave ? SPOT_YES : SPOT_NONE;
    case PAGE_OPTION:
        if (y < OPTION_GROUP_Y)
            return SPOT_TAB + max(0, min((x - AREA_X) / (OPTION_TAB_W + 2), OPTION_TABS - 1));
        if (y < OPTION_PANEL_Y)
        {
            int count = OptionGroupCount(sOptionGroups[sNow.optionGroup].tab);

            return count > 1 ? SPOT_GROUP + max(0, min((x - AREA_X) * count / AREA_W, count - 1)) : SPOT_NONE;
        }
        y = (y - OPTION_PANEL_Y - 2) / OPTION_H;
        return y < sOptionGroups[sNow.optionGroup].count ? SPOT_OPTION + y : SPOT_NONE;
    }
    return SPOT_NONE;
}

static void GoTo(int page)
{
    if (page == PAGE_POKEDEX)
    {
        Request(OPTION_POKEDEX, 0, 0);
        if (sRequest.option == OPTION_NONE)
            return;
    }
    else if (sNow.page != page)
        PlaySE(SE_SELECT);
    sNow.page = page;
}

static void ChangePocket(int by)
{
    sNow.pocket = (sNow.pocket + NUM_BAG_POCKETS + by) % NUM_BAG_POCKETS;
    sNow.itemScroll = 0;
    sNow.itemChosen = 0;
    PlaySE(SE_SELECT);
}

static void Tap(int spot, int x, int y)
{
    if (spot == SPOT_LOG)
        sNow.log = !sNow.log;
    else if (spot >= SPOT_ACTION && spot < SPOT_ROW)
        TapBattle(spot);
    else if (spot >= SPOT_DOCK && spot < SPOT_DOCK + PAGE_COUNT)
    {
        if (!sNow.window)
            GoTo(spot - SPOT_DOCK);
        else
        {
            sLeaving.on = true;
            sLeaving.page = spot - SPOT_DOCK;
            sLeaving.until = sStep + 600;
        }
    }
    else if (spot == SPOT_ITEM)
        sSelectUntil = sStep + 4;
    else if (spot == SPOT_RUN)
    {
        sRunChosen = !sRunChosen;
        PlaySE(SE_SELECT);
    }
    else if (spot == SPOT_ZOOM)
    {
        sNow.zoom = !sNow.zoom;
        PlaySE(SE_SELECT);
    }
    else if (spot == SPOT_MAP)
        TapMap(x, y);
    else if (spot == SPOT_TITLE || spot == SPOT_WILD)
    {
        if (spot == SPOT_TITLE)
            sNow.wild = !sNow.wild;
        else
            sNow.wildPage = (sNow.wildPage + 1) % sNow.wildPages;
        GatherWild();
        PlaySE(SE_SELECT);
    }
    else if (spot == SPOT_POCKET_BACK)
        ChangePocket(-1);
    else if (spot == SPOT_POCKET_NEXT)
        ChangePocket(1);
    else if (spot == SPOT_CANCEL)
        GoTo(PAGE_MAP);
    else if (spot == SPOT_FLIP)
    {
        sNow.cardBack = !sNow.cardBack;
        PlaySE(SE_CARD_FLIP);
    }
    else if (spot == SPOT_YES)
        Request(OPTION_SAVE, 0, 0);
    else if (spot >= SPOT_TAB && spot < SPOT_TAB + OPTION_TABS)
    {
        sNow.optionGroup = OptionTabGroup(spot - SPOT_TAB, 0);
        PlaySE(SE_SELECT);
    }
    else if (spot >= SPOT_GROUP && spot < SPOT_GROUP + OPTION_GROUPS)
    {
        sNow.optionGroup = OptionTabGroup(sOptionGroups[sNow.optionGroup].tab, spot - SPOT_GROUP);
        PlaySE(SE_SELECT);
    }
    else if (spot >= SPOT_MON && spot < SPOT_MON + PARTY_SIZE)
        Request(OPTION_POKEMON, 0, spot - SPOT_MON);
    else if (spot >= SPOT_OPTION && spot < SPOT_OPTION + OPTION_ROWS)
    {
        int option = sOptionGroups[sNow.optionGroup].rows[spot - SPOT_OPTION];

        /* The left half of the control goes back. */
        if (option == OPT_LOG)
            sNow.log = TRUE;
        else if (OptionIsButton(option))
        {
            if (sNow.free)
                Extras_Act(option - OPT_EXTRA);
            else
                PlaySE(SE_FAILURE);
            return;
        }
        else if (sNow.free)
            ChangeOption(option, x < (OptionLeft(option) + OPTION_RIGHT) / 2 ? -1 : 1);
        PlaySE(SE_SELECT);
    }
    else if (spot >= SPOT_ROW)
    {
        /* A second tap on an item opens the bag on it. */
        if (sNow.itemChosen == spot - SPOT_ROW)
            Request(OPTION_BAG, sNow.pocket, spot - SPOT_ROW);
        sNow.itemChosen = spot - SPOT_ROW;
    }
}

static void FollowFinger(void)
{
    int x = 0, y = 0;
    bool down = Test_Touch(CtrPlatform_Touch(&x, &y), &x, &y);

    x = max(0, min(x, SCREEN_W - 1));
    y = max(0, min(y, SCREEN_H - 1));
    if (down && !sFinger.down)
    {
        sFinger.startX = x;
        sFinger.startY = y;
        sFinger.dragged = false;
        sFinger.held = 0;
        sFinger.spot = SpotAt(x, y);
        sFinger.scrollX = sNow.viewX;
        sFinger.scrollY = sNow.page == PAGE_MAP ? sNow.viewY : sNow.itemScroll;
    }
    if (down)
    {
        sFinger.x = x;
        sFinger.y = y;
        if (abs(x - sFinger.startX) > TAP_SLACK || abs(y - sFinger.startY) > TAP_SLACK)
            sFinger.dragged = true;
        if (sFinger.dragged && sFinger.spot == SPOT_MAP && sNow.zoom)
        {
            sNow.viewX = sFinger.scrollX + sFinger.startX - x;
            sNow.viewY = sFinger.scrollY + sFinger.startY - y;
            LimitMapView();
        }
        else if (sFinger.dragged && sFinger.spot >= SPOT_ROW && sNow.page == PAGE_BAG)
            sNow.itemScroll = sFinger.scrollY + sFinger.startY - y;
    }
    /* Held on the item to give: on through the pocket. */
    if (down && !sFinger.dragged && sFinger.spot >= SPOT_OPTION && sFinger.spot < SPOT_OPTION + OPTION_ROWS && sNow.free
     && sOptionGroups[sNow.optionGroup].rows[sFinger.spot - SPOT_OPTION] == EXTRA(GIVE_ITEM) && ++sFinger.held > 30)
    {
        if (sFinger.held % 5 == 0)
            ChangeOption(EXTRA(GIVE_ITEM), x < (OptionLeft(EXTRA(GIVE_ITEM)) + OPTION_RIGHT) / 2 ? -1 : 1);
    }
    else if (!down && sFinger.down && !sFinger.dragged && sFinger.held <= 30 && sFinger.spot != SPOT_NONE
          && SpotAt(sFinger.x, sFinger.y) == sFinger.spot)
        Tap(sFinger.spot, sFinger.x, sFinger.y);
    sFinger.down = down;
    /* Rows past the 8 bits of `pressed` have no pressed look. */
    sNow.pressed = down && !sFinger.dragged && sFinger.spot < SPOT_ROW ? sFinger.spot : SPOT_NONE;
}

uint16_t Bottom_Keys(uint16_t held)
{
    if (sLeaving.on && sNow.window && !gPaletteFade.active && sStep % 12 < 3)
        held |= B_BUTTON;
    if (sSaving.on && sStep > sSaving.from + 8)
    {
        if (!ArePlayerFieldControlsLocked() || sStep > sSaving.from + 1800)
            sSaving.on = false;
        else if (sStep % 12 < 3)
            held |= A_BUTTON;
    }
    if (sStep < sBackUntil && sNow.window)
        held |= B_BUTTON;
    if (sStep < sSelectUntil)
        held |= SELECT_BUTTON;
    /* RUN: B is held for the player while walking, and B then walks. */
    if (sNow.run && sNow.hasShoes && gMain.callback1 == CB1_Overworld && !ArePlayerFieldControlsLocked()
     && sTop.state == TOP_LIVE && (held & DPAD_ANY))
        held ^= B_BUTTON;
    return held;
}

/* ── Each game step ───────────────────────────────────────────────────────── */

/* Reading the party and the bag decodes them, so not at every step. */
#define GATHER_STEPS 8
#define ICON_STEPS   16

static void Gather(void)
{
    /* The save blocks hold the player's game from the moment that the field
     * first runs. */
    if (gMain.callback1 == CB1_Overworld && !sNow.playing)
    {
        sNow.playing = TRUE;
        /* A test script counts its steps at the walking speed. */
        sRunChosen = Test_SavePath() == NULL;
    }
    if (!sNow.playing)
        return;
    sNow.window = sTop.state == TOP_HELD && sTop.left;
    sNow.run = sRunChosen;
    sNow.minute = Extras_Minute();
    sNow.free = sTop.state == TOP_LIVE && sStep - sLastAsked < FREE_STEPS && !ArePlayerFieldControlsLocked();
    if (sTop.state == TOP_LIVE && FuncIsActiveTask(Task_StartMenuHandleInput) && sStep - sLastAsked < 2)
        sNow.free = TRUE;
    GatherBattle();
    if (sNow.battle.on || sStep % GATHER_STEPS != 0)
        return;
    sNow.hasPokedex = FlagGet(FLAG_SYS_POKEDEX_GET);
    sNow.hasParty = FlagGet(FLAG_SYS_POKEMON_GET);
    sNow.hasShoes = FlagGet(FLAG_SYS_B_DASH);
    sNow.canSave = !GetSafariZoneFlag();
    sNow.gender = gSaveBlock2Ptr->playerGender;
    sNow.registered = gSaveBlock1Ptr->registeredItem < ITEMS_COUNT ? gSaveBlock1Ptr->registeredItem : ITEM_NONE;
    GatherTrainer();
    GatherMap();
    GatherWild();
    if (sNow.page == PAGE_PARTY || sNow.page == PAGE_SAVE)
        GatherParty();
    else if (sNow.page == PAGE_BAG)
        GatherBag();
    else if (sNow.page == PAGE_OPTION)
        GatherOptions();
}

void Bottom_Step(void)
{
    u8 page = sNow.page, pocket = sNow.pocket;
    u32 icons = sStep / ICON_STEPS;
    bool changed, walking;

    sStep++;
    if (sRequest.option != OPTION_NONE && sStep >= sRequest.until)
    {
        sRequest.option = OPTION_NONE;
        if (sNow.page == PAGE_POKEDEX && sTop.state == TOP_LIVE)
            sNow.page = PAGE_MAP;
    }
    FollowTop();
    FollowFinger();
    if (sNow.page != page || sNow.pocket != pocket)
        sStep += (GATHER_STEPS - sStep % GATHER_STEPS) % GATHER_STEPS; /* the new page's values at once */
    Gather();
    sNow.itemScroll = max(0, min(sNow.itemScroll, MaxItemScroll()));
    if (sLeaving.on && (sNow.free || sStep >= sLeaving.until))
    {
        sLeaving.on = false;
        if (sNow.free)
            GoTo(sLeaving.page);
    }

    if (sNow.log)
    {
        /* The log is the platform's own picture; it grows by itself. */
        if (!sDrawn.log || sStep % 16 == 0)
            CtrPlatform_ShowBottom(NULL, 0, SCREEN_W);
        sDrawn.log = TRUE;
        return;
    }
    if (sNow.battle.on)
    {
        u8 foreground, background, shadow;

        SaveTextColors(&foreground, &background, &shadow);
        GenerateFontHalfRowLookupTable(1, 0, 2);
        WarmBattle();
        RestoreTextColors(&foreground, &background, &shadow);
    }
    changed = !sEverDrawn || memcmp(&sNow, &sDrawn, sizeof(sNow)) != 0;
    walking = sNow.playing && sNow.page == PAGE_PARTY && !sNow.window && !sNow.battle.on && sStep / ICON_STEPS != icons;
    if (changed || walking)
    {
        u8 foreground, background, shadow;

        SaveTextColors(&foreground, &background, &shadow);
        GenerateFontHalfRowLookupTable(1, 0, 2);
        DrawAll();
        RestoreTextColors(&foreground, &background, &shadow);
        sDrawn = sNow;
        sEverDrawn = true;
        CtrPlatform_ShowBottom(sCanvas, 0, SCREEN_W);
    }
}

void Bottom_Reset(void)
{
    bool8 log = sNow.log;

    memset(&sNow, 0, sizeof(sNow));
    sNow.log = log;
    sRequest.option = OPTION_NONE;
    sOpenedByTouch = FALSE;
    sTop.state = TOP_LIVE;
    sLeaving.on = false;
    sSaving.on = false;
    sEverDrawn = false;
}

const uint16_t *Bottom_Canvas(void)
{
    return sCanvas;
}
