/*
 * The world on the whole top screen: 400x240 of it instead of 240x160.
 *
 * As in Emerald 3DS (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0), whose
 * field_camera.c and fieldmap.c were the model for what to show: the screen's
 * middle is the GBA's, one GBA pixel is one screen pixel, and past the map come
 * its neighbours, theirs, and then the border of the nearest of them. The drawing
 * is this port's own, for a software picture.
 *
 * The field's three backgrounds scroll together, so they are kept as one
 * picture: 512x512 pixels that the screen moves over, wrapping round, where each
 * pixel is the topmost opaque one of the three and says which of them it is of.
 * A frame looks its colours up, column by column, straight into the screen's
 * layout, and puts the sprites and the text on it. A sprite pixel is hidden where
 * the picture's is of a background in front of it. The metatiles that come into
 * view are drawn as the camera moves, and those whose tiles the game changed
 * (water, flowers, doors) again.
 *
 * Neighbours with another tileset are drawn with their own: its tiles are
 * unpacked here, and its colours go through the fade that the palette on screen
 * has been through.
 *
 * The text is the GBA's, moved: what belongs to the bottom of the screen to the
 * bottom, the corners to the corners (FindParts).
 *
 * Caves' circle of light, the banner of a field move and the transitions into
 * battle change registers from line to line or use windows. They are drawn by
 * the same steps, with a mask and with each line's own registers; past the GBA's
 * edges its outermost lines and columns go on.
 *
 * A bridge unit: game headers and the C library, no libctru.
 */

#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "field_camera.h"
#include "fieldmap.h"
#include "main.h"
#include "overworld.h"
#include "palette.h"
#include "sprite.h"

#include "3ds_extras.h"
#include "3ds_platform.h"
#include "3ds_wide.h"
#include "port_wide.h"

#define SCREEN_W CTR_TOP_WIDTH
#define SCREEN_H CTR_TOP_HEIGHT
#define GBA_W CTR_GBA_WIDTH
#define GBA_H CTR_GBA_HEIGHT

/* ── The picture of the ground ────────────────────────────────────────────── */

#define RING 512
#define CELLS (RING / 8)

/* Pixels: twice the place of the colour in sColors (so it is a byte offset),
 * and which background it is of, 1 to 3: its priority. Columns from left to
 * right, each from the bottom up, as on the screen. */
#define PIXEL(color, level) ((u16)((color) << 1 | (level) << 12))
#define PIXEL_COLOR 0x7FE
static u16 sGround[RING][RING] __attribute__((aligned(4)));

/* The tilemaps: BG1 to BG3's entries, and whose tiles a cell has. */
static u16 sCells[3][CELLS][CELLS];
static u8 sCellBank[CELLS][CELLS];
static u32 sDirty[CELLS][CELLS / 32];
static bool sAnyDirty;

/* The field's tiles as last drawn, to see which have changed. */
#define FIELD_TILES NUM_TILES_TOTAL
static u32 sTiles[FIELD_TILES][8];

/* Where the camera's metatile is in the picture, in metatiles. */
static int sRingX, sRingY;
/* The pixel at the GBA screen's top left, in the picture. */
static int sShownX, sShownY;
static u16 sFieldHofs, sFieldVofs;

/* Metatiles drawn around the camera's: the screen, and room for a step and for
 * the camera's shaking. */
#define VIEW_WEST  (-7)
#define VIEW_EAST  22
#define VIEW_NORTH (-3)
#define VIEW_SOUTH 18

/* ── Other tilesets ───────────────────────────────────────────────────────── */

#define BANKS 8
#define BANK_TILES (NUM_TILES_TOTAL - NUM_TILES_IN_PRIMARY)
#define BANK_PALETTES (NUM_PALS_TOTAL - NUM_PALS_IN_PRIMARY)
static struct
{
    const struct Tileset *tileset;
    u32 tiles[BANK_TILES][8];
} sBanks[BANKS];
static int sNextBank;

/* Colours: the palette on screen, then each bank's six. */
#define COLORS (256 + BANKS * BANK_PALETTES * 16)
static u16 sColors[COLORS]; /* the screen's RGB565 */
static u16 sGbaColors[COLORS];
static u16 sSpriteColors[256]; /* the world's, in the light of the hour */

static u16 ToScreen(unsigned color)
{
    unsigned g = color >> 5 & 31;

    return (color & 31) << 11 | (g << 1 | g >> 4) << 5 | (color >> 10 & 31);
}

/* ── The maps in sight ────────────────────────────────────────────────────── */

struct Place
{
    const struct MapHeader *map;
    int id;   /* group and number */
    int x, y; /* of its corner, from the current map's, in metatiles */
    u8 bank;  /* 0: the tileset loaded */
};

#define PLACES 16
static struct Place sPlaces[PLACES];
static int sPlaceCount;
static const struct MapLayout *sPlacesFor;

static u8 BankFor(const struct Tileset *tileset)
{
    if (tileset == NULL || tileset == gMapHeader.mapLayout->secondaryTileset)
        return 0;
    for (int i = 0; i < BANKS; i++)
        if (sBanks[i].tileset == tileset)
            return i + 1;
    /* One that no map in sight has. */
    for (int tries = 0; tries < BANKS; tries++)
    {
        int i = sNextBank;
        bool used = false;

        sNextBank = (sNextBank + 1) % BANKS;
        for (int p = 0; p < sPlaceCount; p++)
            used |= sPlaces[p].bank == i + 1;
        if (used)
            continue;
        sBanks[i].tileset = NULL;
        if (!tileset->isCompressed)
            memcpy(sBanks[i].tiles, tileset->tiles, sizeof(sBanks[i].tiles));
        else if (tileset->tiles[0] >> 8 <= sizeof(sBanks[i].tiles))
        {
            memset(sBanks[i].tiles, 0, sizeof(sBanks[i].tiles));
            LZ77UnCompWram(tileset->tiles, sBanks[i].tiles);
        }
        else
            return 0;
        sBanks[i].tileset = tileset;
        return i + 1;
    }
    return 0;
}

static void FindPlaces(void)
{
    sPlacesFor = gMapHeader.mapLayout;
    sPlaces[0] = (struct Place){ &gMapHeader, gSaveBlock1Ptr->location.mapGroup << 8 | gSaveBlock1Ptr->location.mapNum, 0, 0, 0 };
    sPlaceCount = 1;
    /* The map's neighbours, then the neighbours' (those up to `end`). */
    for (int p = 0, end = 1, depth = 0; depth < 2; depth++, end = sPlaceCount)
    {
        for (; p < end; p++)
        {
            const struct MapConnections *connections = sPlaces[p].map->connections;
            const struct MapLayout *from = sPlaces[p].map->mapLayout;

            for (int i = 0; connections != NULL && i < connections->count; i++)
            {
                const struct MapConnection *c = &connections->connections[i];
                const struct MapHeader *map;
                struct Place place = { NULL, c->mapGroup << 8 | c->mapNum, sPlaces[p].x, sPlaces[p].y, 0 };
                bool known = false;

                if (c->direction < CONNECTION_SOUTH || c->direction > CONNECTION_EAST)
                    continue;
                for (int j = 0; j < sPlaceCount; j++)
                    known |= sPlaces[j].id == place.id;
                map = GetMapHeaderFromConnection(c);
                if (known || sPlaceCount == PLACES || map == NULL || map->mapLayout == NULL)
                    continue;
                place.map = map;
                if (c->direction == CONNECTION_SOUTH || c->direction == CONNECTION_NORTH)
                {
                    place.x += (s32)c->offset;
                    place.y += c->direction == CONNECTION_SOUTH ? from->height : -map->mapLayout->height;
                }
                else
                {
                    place.y += (s32)c->offset;
                    place.x += c->direction == CONNECTION_EAST ? from->width : -map->mapLayout->width;
                }
                /* Too far off to be seen. */
                if (place.x > gMapHeader.mapLayout->width + VIEW_EAST || place.y > gMapHeader.mapLayout->height + VIEW_SOUTH
                 || place.x + map->mapLayout->width < -VIEW_EAST || place.y + map->mapLayout->height < -VIEW_SOUTH
                 || map->mapLayout->primaryTileset != gMapHeader.mapLayout->primaryTileset)
                    continue;
                place.bank = BankFor(map->mapLayout->secondaryTileset);
                sPlaces[sPlaceCount++] = place;
            }
        }
    }
}

/* How far a place is outside a map, 0 within it. */
static int DistanceFrom(const struct Place *place, int x, int y)
{
    int dx = x - place->x, dy = y - place->y;

    dx = dx < 0 ? -dx : dx - place->map->mapLayout->width + 1;
    dy = dy < 0 ? -dy : dy - place->map->mapLayout->height + 1;
    dx = dx > dy ? dx : dy;
    return dx > 0 ? dx : 0;
}

/* The metatile there (map grid coordinates), and the map it is of. */
static int MetatileAt(int x, int y, const struct Place **of)
{
    const struct Place *nearest = NULL;
    const struct MapLayout *layout;
    int nearestDistance = 0x7FFF;

    x -= MAP_OFFSET;
    y -= MAP_OFFSET;
    for (int i = 0; i < sPlaceCount; i++)
    {
        const struct Place *place = &sPlaces[i];
        int distance = DistanceFrom(place, x, y);

        if (distance == 0)
        {
            *of = place;
            if (i == 0)
                return MapGridGetMetatileIdAt(x + MAP_OFFSET, y + MAP_OFFSET);
            layout = place->map->mapLayout;
            return layout->map[(y - place->y) * layout->width + x - place->x] & MAPGRID_METATILE_ID_MASK;
        }
        /* Of two as near, always the same, whichever the player is on. */
        if (place->map->mapLayout->border != NULL && place->map->mapLayout->borderWidth != 0
         && (distance < nearestDistance || (distance == nearestDistance && place->id < nearest->id)))
        {
            nearest = place;
            nearestDistance = distance;
        }
    }
    *of = &sPlaces[0];
    if (nearest == NULL)
        return 0;
    *of = nearest;
    layout = nearest->map->mapLayout;
    x = (x - nearest->x) % layout->borderWidth;
    y = (y - nearest->y) % layout->borderHeight;
    x += x < 0 ? layout->borderWidth : 0;
    y += y < 0 ? layout->borderHeight : 0;
    return layout->border[y * layout->borderWidth + x] & MAPGRID_METATILE_ID_MASK;
}

/* ── Drawing metatiles into it ────────────────────────────────────────────── */

static void PutMetatile(int x, int y, const u16 *tiles, int layerType, u8 bank)
{
    int column = (sRingX + x - gSaveBlock1Ptr->pos.x) * 2, row = (sRingY + y - gSaveBlock1Ptr->pos.y) * 2;

    for (int i = 0; i < 4; i++)
    {
        int cx = (column + (i & 1)) & (CELLS - 1), cy = (row + (i >> 1)) & (CELLS - 1);
        u16 bottom, middle, top;

        /* As DrawMetatile in field_camera.c. */
        switch (layerType)
        {
        case METATILE_LAYER_TYPE_SPLIT:
            bottom = tiles[i];
            middle = 0;
            top = tiles[i + 4];
            break;
        case METATILE_LAYER_TYPE_COVERED:
            bottom = tiles[i];
            middle = tiles[i + 4];
            top = 0;
            break;
        default:
            bottom = 0x3014;
            middle = tiles[i];
            top = tiles[i + 4];
            break;
        }
        if (sCells[0][cy][cx] == top && sCells[1][cy][cx] == middle && sCells[2][cy][cx] == bottom
         && sCellBank[cy][cx] == bank)
            continue;
        sCells[0][cy][cx] = top;
        sCells[1][cy][cx] = middle;
        sCells[2][cy][cx] = bottom;
        sCellBank[cy][cx] = bank;
        sDirty[cy][cx / 32] |= 1u << (cx & 31);
        sAnyDirty = true;
    }
}

static void DrawMetatileAt(int x, int y)
{
    const struct Place *place;
    int metatile = MetatileAt(x, y, &place);
    const struct MapLayout *layout = place->map->mapLayout;
    const struct Tileset *tileset;

    if (metatile >= NUM_METATILES_TOTAL)
        metatile = 0;
    tileset = metatile < NUM_METATILES_IN_PRIMARY ? layout->primaryTileset : layout->secondaryTileset;
    if (metatile >= NUM_METATILES_IN_PRIMARY)
        metatile -= NUM_METATILES_IN_PRIMARY;
    PutMetatile(x, y, tileset->metatiles + metatile * NUM_TILES_PER_METATILE,
                ExtractMetatileAttribute(tileset->metatileAttributes[metatile], METATILE_ATTRIBUTE_LAYER_TYPE), place->bank);
}

static void DrawMetatiles(int west, int east, int north, int south)
{
    for (int y = north; y < south; y++)
        for (int x = west; x < east; x++)
            DrawMetatileAt(gSaveBlock1Ptr->pos.x + x, gSaveBlock1Ptr->pos.y + y);
}

void Port_WideDrawAll(void)
{
    /* A bank may have become another tileset's: nothing drawn with one stays. */
    for (int i = 0; i < CELLS * CELLS; i++)
        if ((&sCellBank[0][0])[i] != 0)
            (&sCellBank[0][0])[i] = 0xFF;
    FindPlaces();
    DrawMetatiles(VIEW_WEST, VIEW_EAST, VIEW_NORTH, VIEW_SOUTH);
}

static bool InView(int x, int y)
{
    int dx = x - gSaveBlock1Ptr->pos.x, dy = y - gSaveBlock1Ptr->pos.y;

    return sPlaceCount != 0 && dx >= VIEW_WEST && dx < VIEW_EAST && dy >= VIEW_NORTH && dy < VIEW_SOUTH;
}

void Port_WideDrawAt(int x, int y)
{
    if (InView(x, y))
        DrawMetatileAt(x, y);
}

void Port_WideDrawDoor(int x, int y, const u16 *tiles)
{
    if (InView(x, y))
        PutMetatile(x, y, tiles, METATILE_LAYER_TYPE_COVERED, 0);
}

void Port_WideMoved(int dx, int dy)
{
    sRingX += dx;
    sRingY += dy;
    if (gMapHeader.mapLayout != sPlacesFor)
    {
        /* Into the next map: its tiles are loaded, and others are strange now. */
        Port_WideDrawAll();
        return;
    }
    if (dx > 0)
        DrawMetatiles(VIEW_EAST - dx, VIEW_EAST, VIEW_NORTH, VIEW_SOUTH);
    if (dx < 0)
        DrawMetatiles(VIEW_WEST, VIEW_WEST - dx, VIEW_NORTH, VIEW_SOUTH);
    if (dy > 0)
        DrawMetatiles(VIEW_WEST, VIEW_EAST, VIEW_SOUTH - dy, VIEW_SOUTH);
    if (dy < 0)
        DrawMetatiles(VIEW_WEST, VIEW_EAST, VIEW_NORTH, VIEW_NORTH - dy);
}

/* A cell's 64 pixels, from its three tiles. */
static void DrawCell(int cx, int cy)
{
    int bank = sCellBank[cy][cx];
    u16 pixels[8][8]; /* by column */

    if (bank == 0xFF)
        return;
    for (int i = 0; i < 64; i++)
        (&pixels[0][0])[i] = PIXEL(0, 3);
    for (int layer = 2; layer >= 0; layer--)
    {
        unsigned entry = sCells[layer][cy][cx], tile = entry & 0x3FF, palette = entry >> 12;
        const u32 *rows = sTiles[tile];
        int color = palette * 16;

        if (bank != 0)
        {
            if (tile >= NUM_TILES_IN_PRIMARY)
                rows = sBanks[bank - 1].tiles[tile - NUM_TILES_IN_PRIMARY];
            if (palette >= NUM_PALS_IN_PRIMARY && palette < NUM_PALS_TOTAL)
                color = 256 + ((bank - 1) * BANK_PALETTES + palette - NUM_PALS_IN_PRIMARY) * 16;
        }
        for (int y = 0; y < 8; y++)
        {
            u32 bits = rows[(entry & 0x800) ? 7 - y : y];
            int x = (entry & 0x400) ? 7 : 0, step = (entry & 0x400) ? -1 : 1;

            for (; bits != 0; bits >>= 4, x += step)
                if (bits & 15)
                    pixels[x][7 - y] = PIXEL(color + (bits & 15), layer + 1);
        }
    }
    for (int x = 0; x < 8; x++)
        memcpy(&sGround[cx * 8 + x][RING - 8 - cy * 8], pixels[x], sizeof(pixels[x]));
}

static void DrawDirtyCells(void)
{
    if (!sAnyDirty)
        return;
    for (int cy = 0; cy < CELLS; cy++)
        for (int i = 0; i < CELLS / 32; i++)
            for (; sDirty[cy][i] != 0; sDirty[cy][i] &= sDirty[cy][i] - 1)
                DrawCell(i * 32 + __builtin_ctz(sDirty[cy][i]), cy);
    sAnyDirty = false;
}

/* The game animates tiles by writing over them. */
static void TakeChangedTiles(void)
{
    static u32 sChanged[FIELD_TILES / 32];
    const u32 *vram = (const u32 *)(VRAM + ((REG_BG3CNT >> 2) & 3) * 0x4000);
    bool any = false;

    memset(sChanged, 0, sizeof(sChanged));
    for (int tile = 0; tile < FIELD_TILES; tile++, vram += 8)
    {
        if (memcmp(sTiles[tile], vram, 32) == 0)
            continue;
        memcpy(sTiles[tile], vram, 32);
        sChanged[tile / 32] |= 1u << (tile & 31);
        any = true;
    }
    if (!any)
        return;
    for (int layer = 0; layer < 3; layer++)
        for (int cy = 0; cy < CELLS; cy++)
            for (int cx = 0; cx < CELLS; cx++)
            {
                unsigned tile = sCells[layer][cy][cx] & 0x3FF;

                if (sChanged[tile / 32] & 1u << (tile & 31))
                    sDirty[cy][cx / 32] |= 1u << (cx & 31);
            }
    sAnyDirty = true;
}

/* ── Is it the field? ─────────────────────────────────────────────────────── */

static bool sField, sTransition;         /* seen in this V-blank handler */
static bool sShowField, sShowTransition; /* for the next picture */
static bool sTransitionRuns, sTextIsPicture;

void Wide_BeginVBlank(void)
{
    sField = sTransition = false;
}

void Wide_EndVBlank(void)
{
    /* A transition has the field's last picture to work on. */
    sShowTransition = sTransition && (sShowField || sShowTransition);
    sShowField = sField;
    sTextIsPicture = sShowTransition || sTransitionRuns;
    sTransitionRuns = false;
}

bool Wide_Active(void)
{
    return sShowField || sShowTransition;
}

void Wide_Reset(void)
{
    sShowField = sShowTransition = false;
    sPlaceCount = 0;
    sPlacesFor = NULL;
}

void Port_WideScroll(int x, int y)
{
    sField = sPlaceCount != 0;
    sShownX = sRingX * 16 + x;
    sShownY = sRingY * 16 + y;
    sFieldHofs = REG_BG1HOFS;
    sFieldVofs = REG_BG1VOFS;
    DrawDirtyCells();
}

void Port_WideTransition(void)
{
    sTransition = true;
}

void Port_WideTransitionRuns(void)
{
    sTransitionRuns = true;
}

/* ── Sprites as the game has them ─────────────────────────────────────────── */

enum { SPRITE_WORLD, SPRITE_SCREEN, SPRITE_FOG };

struct Entry
{
    s16 x, y; /* on the GBA's screen */
    u8 kind;
};
static struct Entry sBuilt[128], sEntries[128];
static int sBuiltCount, sEntryCount;

void Port_WideSpritesBegin(void)
{
    sBuiltCount = 0;
}

void Port_WideSpriteAdded(const struct Sprite *sprite, int first, int end)
{
    int x = sprite->x + sprite->x2 + sprite->centerToCornerVecX;
    int y = sprite->y + sprite->y2 + sprite->centerToCornerVecY;
    int kind = SPRITE_SCREEN;

    if (sprite->coordOffsetEnabled)
    {
        x += gSpriteCoordOffsetX;
        y += gSpriteCoordOffsetY;
        kind = SPRITE_WORLD;
    }
    else if (Port_IsFogSprite(sprite))
        kind = SPRITE_FOG;
    x = (s16)x;
    y = (s16)y;
    for (int i = first; i < end; i++)
    {
        /* The hardware's 9 and 8 bits, next to where the sprite really is. */
        const struct OamData *oam = &gMain.oamBuffer[i];

        sBuilt[i].x = x + (((oam->x - x + 256) & 511) - 256);
        sBuilt[i].y = y + (((oam->y - y + 128) & 255) - 128);
        sBuilt[i].kind = kind;
    }
    sBuiltCount = end;
}

void Port_WideSpritesLoaded(void)
{
    memcpy(sEntries, sBuilt, sizeof(sEntries));
    sEntryCount = sBuiltCount;
}

/* ── A picture ────────────────────────────────────────────────────────────── */

/* The registers of each line. */
struct Line
{
    u16 hofs, vofs;   /* of the field, as moved from what the field set */
    u16 textX, textY; /* BG0's */
    u16 win[6];       /* WIN0H, WIN1H, WIN0V, WIN1V, WININ, WINOUT */
    u16 blend, alpha, shade, mosaic;
};
static struct Line sLines[GBA_H];

void Wide_TakeLine(int line)
{
    struct Line *l = &sLines[line];
    const vu16 *win = &REG_WIN0H;

    l->hofs = REG_BG1HOFS - sFieldHofs;
    l->vofs = REG_BG1VOFS - sFieldVofs;
    l->textX = REG_BG0HOFS;
    l->textY = REG_BG0VOFS;
    for (int i = 0; i < 6; i++)
        l->win[i] = win[i];
    l->blend = REG_BLDCNT;
    l->alpha = REG_BLDALPHA;
    l->shade = REG_BLDY;
    l->mosaic = (REG_BG1CNT & BGCNT_MOSAIC) ? REG_MOSAIC : 0;
}

/* What the masked way of drawing has to know, by pixel: the layers shown there
 * (a bit each, as in WININ) and whether effects apply. NULL: everything is shown
 * and nothing has an effect. */
static u8 (*sMask)[SCREEN_H];
#define LAYER_TEXT    0x01
#define LAYER_SPRITES 0x10
#define LAYER_EFFECTS 0x20

static u16 *sOut;

/* From a row of the screen to the GBA line whose registers it has. Past the GBA's
 * the two outermost take turns: some transitions move every other line. */
static const struct Line *LineOf(int row)
{
    row -= PORT_VIEW_Y;
    return &sLines[row < 0 ? row & 1 : row >= GBA_H ? GBA_H - 2 + (row & 1) : row];
}

static unsigned Coefficient(unsigned value)
{
    value &= 31;
    return value > 16 ? 16 : value;
}

static unsigned Mix(unsigned a, unsigned b, unsigned eva, unsigned evb)
{
    unsigned r = ((a & 31) * eva + (b & 31) * evb) >> 4;
    unsigned g = ((a >> 5 & 31) * eva + (b >> 5 & 31) * evb) >> 4;
    unsigned l = ((a >> 10 & 31) * eva + (b >> 10 & 31) * evb) >> 4;

    return (r > 31 ? 31 : r) | (g > 31 ? 31 : g) << 5 | (l > 31 ? 31 : l) << 10;
}

static unsigned FromScreen(unsigned color)
{
    return color >> 11 | (color >> 6 & 31) << 5 | (color & 31) << 10;
}

/* A pixel of a layer onto the picture, with a GBA colour. `at` counts from the
 * bottom of the column. */
static void PutSlowly(int x, int at, unsigned layer, unsigned color, bool seeThrough)
{
    const struct Line *line = LineOf(SCREEN_H - 1 - at);
    unsigned mask = sMask != NULL ? sMask[x][at] : 0x3F;
    unsigned effect = line->blend >> 6 & 3;
    u16 *out = &sOut[x * SCREEN_H + at];

    if (!(mask & layer))
        return;
    if (!((mask & LAYER_EFFECTS) && (line->blend & layer)))
        effect = 0;
    if (seeThrough || effect == 1)
        color = Mix(color, FromScreen(*out), Coefficient(line->alpha), Coefficient(line->alpha >> 8));
    else if (effect == 2)
        color = Mix(color, 0x7FFF, 16 - Coefficient(line->shade), Coefficient(line->shade));
    else if (effect == 3)
        color = Mix(color, 0, 16 - Coefficient(line->shade), 0);
    *out = ToScreen(color);
}

/* The ground where no line has registers of its own: most of the time. */
static void DrawGround(void)
{
    int left = sShownX - PORT_VIEW_X, bottom = sShownY - PORT_VIEW_Y + SCREEN_H - 1;
    int start = ~bottom & (RING - 1);
    int first = RING - start < SCREEN_H ? RING - start : SCREEN_H;
    u16 *out = sOut;

    for (int x = 0; x < SCREEN_W; x++)
    {
        const u16 *column = sGround[(left + x) & (RING - 1)], *in = column + start;

        for (int part = 0, count = first; part < 2; part++, count = SCREEN_H - first, in = column)
            for (; count > 0; count--)
                *out++ = *(const u16 *)((const u8 *)sColors + (*in++ & PIXEL_COLOR));
    }
}

static unsigned GroundAt(int x, int at)
{
    int gx = x - PORT_VIEW_X, gy = SCREEN_H - 1 - at - PORT_VIEW_Y;

    if (sMask != NULL)
    {
        const struct Line *line = LineOf(SCREEN_H - 1 - at);
        int stepX = (line->mosaic & 15) + 1, stepY = (line->mosaic >> 4 & 15) + 1;

        if (line->mosaic != 0)
        {
            gx -= (gx + 16 * stepX) % stepX;
            gy -= (gy + 16 * stepY) % stepY;
        }
        gx += line->hofs;
        gy += line->vofs;
    }
    return sGround[(sShownX + gx) & (RING - 1)][~(sShownY + gy) & (RING - 1)];
}

static void DrawGroundSlowly(void)
{
    for (int x = 0; x < SCREEN_W; x++)
        for (int at = 0; at < SCREEN_H; at++)
        {
            unsigned pixel = GroundAt(x, at);

            sOut[x * SCREEN_H + at] = sColors[0];
            PutSlowly(x, at, 1 << (pixel >> 12), sGbaColors[(pixel & PIXEL_COLOR) >> 1], false);
        }
}

/* ── Windows ──────────────────────────────────────────────────────────────── */

/* Whether a line is within a window's range, start and end in 8 bits each. */
static bool Within(int at, unsigned range)
{
    int start = range >> 8, end = range & 0xFF;

    return start <= end ? at >= start && at < end : at >= start || at < end;
}

/* The GBA's columns on this screen: its edges are this one's. */
static int WindowX(int x)
{
    return x <= 0 ? 0 : x >= GBA_W ? SCREEN_W : x + PORT_VIEW_X;
}

static void MaskRow(int at, const struct Line *line, int y)
{
    static u8 sRow[SCREEN_W];

    memset(sRow, line->win[5] & 0x3F, SCREEN_W);
    for (int w = 1; w >= 0; w--)
    {
        unsigned range = line->win[w], layers = line->win[4] >> (w * 8) & 0x3F;
        int start = WindowX(range >> 8), end = WindowX(range & 0xFF);

        if (!(REG_DISPCNT & (DISPCNT_WIN0_ON << w)) || !Within(y, line->win[2 + w]))
            continue;
        if ((range >> 8) <= (range & 0xFF))
            memset(sRow + start, layers, end > start ? end - start : 0);
        else
        {
            memset(sRow, layers, end);
            memset(sRow + start, layers, SCREEN_W - start);
        }
    }
    for (int x = 0; x < SCREEN_W; x++)
        sMask[x][at] = sRow[x];
}

/* Whether the ground is where the field put it, in its own colours. */
static bool GroundIsPlain(void)
{
    for (int i = 0; i < GBA_H; i++)
    {
        const struct Line *l = &sLines[i];
        int effect = l->blend >> 6 & 3;

        if (l->hofs != 0 || l->vofs != 0 || l->mosaic != 0)
            return false;
        if ((l->blend & 0x3E) != 0 && (effect == 1 || (effect != 0 && (l->shade & 31) != 0)))
            return false;
    }
    return true;
}

/* Whether the windows show everything everywhere. */
static bool WindowsAreOpen(void)
{
    if (!(REG_DISPCNT & (DISPCNT_WIN0_ON | DISPCNT_WIN1_ON)))
        return true;
    for (int i = 0; i < GBA_H; i++)
    {
        const struct Line *l = &sLines[i];

        if (!(REG_DISPCNT & DISPCNT_WIN0_ON) || l->win[0] >> 8 != 0 || (l->win[0] & 0xFF) < GBA_W
         || l->win[2] >> 8 != 0 || (l->win[2] & 0xFF) < GBA_H || (l->win[4] & 0x1F) != 0x1F)
            return false;
    }
    return true;
}

/* ── Text ─────────────────────────────────────────────────────────────────── */

/* BG0's 30x20 tiles on screen hold the game's windows. Those that touch belong
 * together and go together. */
struct Part
{
    u8 left, right, top, bottom; /* in tiles, all within */
    s16 dx, dy;                  /* from the GBA's screen to this one, in pixels */
};
#define TEXT_W 30
#define TEXT_H 20
#define PARTS 32
static struct Part sParts[PARTS];
static int sPartCount;
static u8 sPartAt[TEXT_H][TEXT_W]; /* the part a tile is of, from 1 */
static bool sBanner;

static unsigned TextEntry(int column, int row)
{
    return ((const u16 *)(VRAM + (REG_BG0CNT >> 8 & 31) * 0x800))[(row & 31) * 32 + (column & 31)];
}

static const u32 *TextTile(unsigned entry)
{
    return (const u32 *)(VRAM + (REG_BG0CNT >> 2 & 3) * 0x4000) + (entry & 0x3FF) * 8;
}

static bool TileIsEmpty(unsigned entry)
{
    const u32 *t = TextTile(entry);

    return (t[0] | t[1] | t[2] | t[3] | t[4] | t[5] | t[6] | t[7]) == 0;
}

/* All the tiles that touch the one at (x, y). */
static void FillPart(struct Part *part, int x, int y)
{
    static const s8 next[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    static u8 sStack[TEXT_W * TEXT_H][2];
    int depth = 1;

    *part = (struct Part){ x, x, y, y, 0, 0 };
    sStack[0][0] = x;
    sStack[0][1] = y;
    sPartAt[y][x] = sPartCount;
    while (depth > 0)
    {
        int px = sStack[--depth][0], py = sStack[depth][1];

        part->left = px < part->left ? px : part->left;
        part->right = px > part->right ? px : part->right;
        part->top = py < part->top ? py : part->top;
        part->bottom = py > part->bottom ? py : part->bottom;
        for (int i = 0; i < 4; i++)
        {
            int nx = px + next[i][0], ny = py + next[i][1];

            if (nx < 0 || nx >= TEXT_W || ny < 0 || ny >= TEXT_H || sPartAt[ny][nx] != 0xFF)
                continue;
            sPartAt[ny][nx] = sPartCount;
            sStack[depth][0] = nx;
            sStack[depth++][1] = ny;
        }
    }
}

static void FindParts(void)
{
    bool bottom = false;

    sPartCount = 0;
    sBanner = false;
    memset(sPartAt, 0, sizeof(sPartAt));
    if (!(REG_DISPCNT & DISPCNT_BG0_ON))
        return;
    /* 0xFF: something, not yet of a part. */
    for (int y = 0; y < TEXT_H; y++)
        for (int x = 0; x < TEXT_W; x++)
        {
            unsigned entry = TextEntry(x, y);

            if (entry != 0 && !TileIsEmpty(entry))
                sPartAt[y][x] = 0xFF;
        }
    for (int y = 0; y < TEXT_H; y++)
        for (int x = 0; x < TEXT_W; x++)
            if (sPartAt[y][x] == 0xFF)
            {
                if (sPartCount < PARTS)
                    sPartCount++;
                FillPart(&sParts[sPartCount - 1], x, y);
            }
    for (int i = 0; i < sPartCount; i++)
        bottom |= sParts[i].bottom >= TEXT_H - 3;
    for (int i = 0; i < sPartCount; i++)
    {
        struct Part *part = &sParts[i];

        /* The banner of a field move goes from edge to edge. */
        if (part->left == 0 && part->right == TEXT_W - 1 && part->top >= 3 && part->bottom < TEXT_H - 3)
            sBanner = true;
        part->dx = PORT_VIEW_X;
        part->dy = bottom ? SCREEN_H - GBA_H : PORT_VIEW_Y;
        if (part->top <= 1 && part->bottom < TEXT_H - 3)
        {
            part->dy = 0;
            if (part->right >= TEXT_W - 3)
                part->dx = SCREEN_W - GBA_W;
            else if (part->left <= 2)
                part->dx = 0;
        }
    }
}

/* A tile of text at a place on the screen. */
static void DrawTextTile(unsigned entry, int x, int y)
{
    const u32 *tile = TextTile(entry);
    const u16 *palette = (const u16 *)PLTT + (entry >> 12) * 16;

    if (x <= -8 || x >= SCREEN_W || y <= -8 || y >= SCREEN_H)
        return;
    for (int row = 0; row < 8; row++)
    {
        u32 bits = tile[(entry & 0x800) ? 7 - row : row];
        int px = (entry & 0x400) ? x + 7 : x, step = (entry & 0x400) ? -1 : 1;
        int at = SCREEN_H - 1 - y - row;

        if (at < 0 || at >= SCREEN_H)
            continue;
        for (; bits != 0; bits >>= 4, px += step)
        {
            if (!(bits & 15) || px < 0 || px >= SCREEN_W)
                continue;
            if (sMask == NULL)
                sOut[px * SCREEN_H + at] = ToScreen(palette[bits & 15]);
            else
                PutSlowly(px, at, LAYER_TEXT, palette[bits & 15], false);
        }
    }
}

/* BG0 as one picture in the middle: its edges go on, or it repeats sideways. */
static void DrawTextWhole(bool repeat)
{
    for (int x = 0; x < SCREEN_W; x++)
        for (int at = 0; at < SCREEN_H; at++)
        {
            int gx = x - PORT_VIEW_X, gy = SCREEN_H - 1 - at - PORT_VIEW_Y;
            const struct Line *line = LineOf(SCREEN_H - 1 - at);
            unsigned entry, color;

            if (!repeat)
            {
                gx = gx < 0 ? 0 : gx >= GBA_W ? GBA_W - 1 : gx;
                gy = gy < 0 ? 0 : gy >= GBA_H ? GBA_H - 1 : gy;
            }
            else if (gy < 0 || gy >= GBA_H)
                continue;
            gx += line->textX;
            gy += line->textY;
            entry = TextEntry(gx >> 3, gy >> 3);
            gx = (entry & 0x400) ? 7 - (gx & 7) : gx & 7;
            gy = (entry & 0x800) ? 7 - (gy & 7) : gy & 7;
            color = TextTile(entry)[gy] >> (gx * 4) & 15;
            if (color != 0)
                PutSlowly(x, at, LAYER_TEXT, ((const u16 *)PLTT)[(entry >> 12) * 16 + color], false);
        }
}

static void DrawText(void)
{
    const struct Line *line = &sLines[0];

    if (!(REG_DISPCNT & DISPCNT_BG0_ON))
        return;
    if (sTextIsPicture || sBanner)
        DrawTextWhole(!sTextIsPicture);
    else if (((line->textX | line->textY) & 0xFF) != 0)
    {
        /* Scrolled: the map's name, coming down at the top left. */
        for (int row = 0; row < 32; row++)
            for (int column = 0; column < 32; column++)
            {
                unsigned entry = TextEntry(column, row);
                int y = (row * 8 - line->textY) & 0xFF;

                if (entry != 0)
                    DrawTextTile(entry, (column * 8 - line->textX) & 0xFF, y >= GBA_H ? y - 256 : y);
            }
    }
    else
    {
        for (int row = 0; row < TEXT_H; row++)
            for (int column = 0; column < TEXT_W; column++)
                if (sPartAt[row][column] != 0)
                {
                    const struct Part *part = &sParts[sPartAt[row][column] - 1];

                    DrawTextTile(TextEntry(column, row), column * 8 + part->dx, row * 8 + part->dy);
                }
    }
}

/* ── Sprites ──────────────────────────────────────────────────────────────── */

struct Drawn
{
    const u16 *oam;
    const u16 *palette;
    u16 colors[16]; /* the same as the screen's, of a sprite with 16 */
    int width, height, priority;
    unsigned tile;
    bool is4bpp, seeThrough;
};

static void PutSpritePixel(const struct Drawn *s, int x, int at, unsigned color)
{
    if ((int)(GroundAt(x, at) >> 12) < s->priority)
        return;
    if (sMask == NULL && !s->seeThrough)
        sOut[x * SCREEN_H + at] = ToScreen(color);
    else
        PutSlowly(x, at, LAYER_SPRITES, color, s->seeThrough);
}

static unsigned SpritePixel(const struct Drawn *s, int tx, int ty)
{
    const u8 *tiles = (const u8 *)VRAM + 0x10000;
    unsigned row = (REG_DISPCNT & DISPCNT_OBJ_1D_MAP) ? s->width >> 3 << !s->is4bpp : 32;
    unsigned at = ((s->tile + (ty >> 3) * row + ((tx >> 3) << !s->is4bpp)) & 0x3FF) * 32;

    if (!s->is4bpp)
        return tiles[(at + (ty & 7) * 8 + (tx & 7)) & 0x7FFF];
    return tiles[at + (ty & 7) * 4 + ((tx & 7) >> 1)] >> ((tx & 1) * 4) & 15;
}

/* Two screen colours mixed, their parts all at once: spread over a word, green has
 * bits 21 to 26, red 11 to 15 and blue 0 to 4, with room between them. */
#define SPREAD(c) (((c) | (u32)(c) << 16) & 0x07E0F81F)

static u16 MixSpread(u32 a, u32 b, unsigned eva, unsigned evb)
{
    u32 sum = (a * eva + b * evb) >> 4;
    u32 over = sum & 0x00010020, overGreen = sum & 0x08000000;

    sum = (sum | (over - (over >> 5)) | (overGreen - (overGreen >> 6))) & 0x07E0F81F;
    return sum | sum >> 16;
}

/* A tile of a sprite where no mask and no line's registers matter, column by
 * column, as the picture lies in memory. */
static void DrawSpriteTile(const struct Drawn *s, const u32 *rows, int left, int top)
{
    bool flipX = s->oam[1] & 0x1000, flipY = s->oam[1] & 0x2000;
    int x0 = left < 0 ? -left : 0, x1 = left > SCREEN_W - 8 ? SCREEN_W - left : 8;
    int y0 = top < 0 ? -top : 0, y1 = top > SCREEN_H - 8 ? SCREEN_H - top : 8;
    unsigned eva = Coefficient(sLines[0].alpha), evb = Coefficient(sLines[0].alpha >> 8);
    unsigned hidden = s->priority << 12;
    u32 used = 0;

    for (int y = 0; y < 8; y++)
        used |= rows[y];
    for (int x = x0; x < x1 && used != 0; x++)
    {
        int shift = (flipX ? 7 - x : x) * 4;
        const u16 *ground = sGround[(sShownX - PORT_VIEW_X + left + x) & (RING - 1)];
        u16 *out = &sOut[(left + x) * SCREEN_H + SCREEN_H - 1 - top];

        for (int y = y0; y < y1; y++)
        {
            unsigned pixel = rows[flipY ? 7 - y : y] >> shift & 15;

            if (pixel == 0 || (ground[~(sShownY - PORT_VIEW_Y + top + y) & (RING - 1)] & 0xF000) < hidden)
                continue;
            if (s->seeThrough)
                out[-y] = MixSpread(SPREAD(s->colors[pixel]), SPREAD(out[-y]), eva, evb);
            else
                out[-y] = s->colors[pixel];
        }
    }
}

static void DrawSpriteAt(const struct Drawn *s, int left, int top)
{
    unsigned attr0 = s->oam[0], attr1 = s->oam[1];
    bool affine = attr0 & 0x100;
    int boxW = s->width << (affine && (attr0 & 0x200)), boxH = s->height << (affine && (attr0 & 0x200));
    int x0 = left < 0 ? -left : 0, x1 = left + boxW > SCREEN_W ? SCREEN_W - left : boxW;
    int y0 = top < 0 ? -top : 0, y1 = top + boxH > SCREEN_H ? SCREEN_H - top : boxH;
    int pa = 0x100, pb = 0, pc = 0, pd = 0x100;

    if (x0 >= x1 || y0 >= y1)
        return;
    if (!affine && s->is4bpp && sMask == NULL)
    {
        unsigned row = (REG_DISPCNT & DISPCNT_OBJ_1D_MAP) ? s->width >> 3 : 32;

        for (int cx = x0 >> 3; cx <= (x1 - 1) >> 3; cx++)
            for (int cy = y0 >> 3; cy <= (y1 - 1) >> 3; cy++)
            {
                int tx = (attr1 & 0x1000) ? (s->width >> 3) - 1 - cx : cx;
                int ty = (attr1 & 0x2000) ? (s->height >> 3) - 1 - cy : cy;

                DrawSpriteTile(s, (const u32 *)(VRAM + 0x10000) + ((s->tile + ty * row + tx) & 0x3FF) * 8,
                               left + cx * 8, top + cy * 8);
            }
        return;
    }
    if (affine)
    {
        const u16 *matrix = (const u16 *)OAM + (attr1 >> 9 & 31) * 16;

        pa = (s16)matrix[3];
        pb = (s16)matrix[7];
        pc = (s16)matrix[11];
        pd = (s16)matrix[15];
    }
    for (int y = y0; y < y1; y++)
    {
        int at = SCREEN_H - 1 - top - y;

        if (!affine && s->is4bpp)
        {
            /* A tile's row at a time. */
            int ty = (attr1 & 0x2000) ? s->height - 1 - y : y;
            unsigned row = (REG_DISPCNT & DISPCNT_OBJ_1D_MAP) ? s->width >> 3 : 32;

            for (int c = x0 >> 3; c <= (x1 - 1) >> 3; c++)
            {
                int from = (attr1 & 0x1000) ? (s->width >> 3) - 1 - c : c;
                u32 bits = *(const u32 *)(VRAM + 0x10000 + ((s->tile + (ty >> 3) * row + from) & 0x3FF) * 32 + (ty & 7) * 4);
                int x = left + c * 8 + ((attr1 & 0x1000) ? 7 : 0), step = (attr1 & 0x1000) ? -1 : 1;

                for (; bits != 0; bits >>= 4, x += step)
                    if ((bits & 15) && x >= 0 && x < SCREEN_W)
                        PutSpritePixel(s, x, at, s->palette[bits & 15]);
            }
            continue;
        }
        for (int x = x0; x < x1; x++)
        {
            int tx = x, ty = y;
            unsigned pixel;

            if (affine)
            {
                int dx = x - boxW / 2, dy = y - boxH / 2;

                tx = ((pa * dx + pb * dy) >> 8) + s->width / 2;
                ty = ((pc * dx + pd * dy) >> 8) + s->height / 2;
                if ((unsigned)tx >= (unsigned)s->width || (unsigned)ty >= (unsigned)s->height)
                    continue;
            }
            else
            {
                if (attr1 & 0x1000)
                    tx = s->width - 1 - x;
                if (attr1 & 0x2000)
                    ty = s->height - 1 - y;
            }
            pixel = SpritePixel(s, tx, ty);
            if (pixel != 0)
                PutSpritePixel(s, left + x, at, s->palette[pixel]);
        }
    }
}

/* Sprites that don't go with the world go with the text they are on: the arrows
 * of a list, the picture of an item. */
static void PlaceWithText(const struct Drawn *s, int *x, int *y)
{
    int column = (*x + s->width / 2) >> 3, row = (*y + s->height / 2) >> 3;
    const struct Part *part = NULL;

    if (!sTextIsPicture && !sBanner)
        for (int i = 0; part == NULL && i < sPartCount; i++)
            if (column >= sParts[i].left - 1 && column <= sParts[i].right + 1
             && row >= sParts[i].top - 1 && row <= sParts[i].bottom + 1)
                part = &sParts[i];
    *x += part != NULL ? part->dx : PORT_VIEW_X;
    *y += part != NULL ? part->dy : PORT_VIEW_Y;
}

static void DrawSprites(unsigned priority)
{
    static const u8 sizes[3][4][2] = {
        { { 8, 8 }, { 16, 16 }, { 32, 32 }, { 64, 64 } },
        { { 16, 8 }, { 32, 8 }, { 32, 16 }, { 64, 32 } },
        { { 8, 16 }, { 8, 32 }, { 16, 32 }, { 32, 64 } },
    };

    if (!(REG_DISPCNT & DISPCNT_OBJ_ON))
        return;
    for (int i = sEntryCount - 1; i >= 0; i--)
    {
        const u16 *oam = (const u16 *)OAM + i * 4;
        unsigned attr0 = oam[0], shape = attr0 >> 14, mode = attr0 >> 10 & 3;
        int x = sEntries[i].x, y = sEntries[i].y;
        struct Drawn s;

        if ((oam[2] >> 10 & 3) != priority || (attr0 & 0x300) == 0x200 || shape == 3 || mode > 1)
            continue;
        s.oam = oam;
        s.width = sizes[shape][oam[1] >> 14][0];
        s.height = sizes[shape][oam[1] >> 14][1];
        s.priority = priority;
        s.tile = oam[2] & 0x3FF;
        s.is4bpp = !(attr0 & 0x2000);
        s.seeThrough = mode == 1;
        s.palette = sEntries[i].kind == SPRITE_SCREEN ? (const u16 *)PLTT + 256 : sSpriteColors;
        s.palette += s.is4bpp ? (oam[2] >> 12) * 16 : 0;
        for (int c = 0; c < 16; c++)
            s.colors[c] = ToScreen(s.palette[c]);
        if (sEntries[i].kind == SPRITE_FOG)
        {
            /* Five by four of 64x64, repeated over the whole screen. Those left
             * of the GBA's are at 480 and more, for the hardware to wrap. */
            if (x >= GBA_W + 32)
                x -= 512;
            for (int fx = (x + PORT_VIEW_X + 640) % 320 - 320; fx < SCREEN_W; fx += 320)
                for (int fy = ((y + PORT_VIEW_Y) & 255) - 256; fy < SCREEN_H; fy += 256)
                    DrawSpriteAt(&s, fx, fy);
            continue;
        }
        if (sEntries[i].kind == SPRITE_SCREEN)
            PlaceWithText(&s, &x, &y);
        else
        {
            x += PORT_VIEW_X;
            y += PORT_VIEW_Y;
        }
        DrawSpriteAt(&s, x, y);
    }
}

/* ── Colours ──────────────────────────────────────────────────────────────── */

/* The colours on screen are the game's, faded: to black, to white, by weather.
 * What became of each step of red, green and blue is read from them. */
static void FadeBanks(void)
{
    s8 faded[3][32];

    memset(faded, -1, sizeof(faded));
    for (int i = 0; i < NUM_PALS_TOTAL * 16; i++)
    {
        unsigned from = gPlttBufferUnfaded[i], to = sGbaColors[i];

        for (int c = 0; (i & 15) != 0 && c < 3; c++)
            faded[c][from >> (c * 5) & 31] = to >> (c * 5) & 31;
    }
    for (int c = 0; c < 3; c++)
    {
        int last = -1;

        for (int v = 0; v < 32; v++)
        {
            if (faded[c][v] < 0)
                continue;
            for (int gap = last + 1; gap < v; gap++)
                faded[c][gap] = last < 0 ? faded[c][v]
                              : faded[c][last] + (faded[c][v] - faded[c][last]) * (gap - last) / (v - last);
            last = v;
        }
        for (int gap = last + 1; gap < 32; gap++)
            faded[c][gap] = last < 0 ? gap : faded[c][last];
    }
    for (int p = 0; p < sPlaceCount; p++)
    {
        int bank = sPlaces[p].bank - 1, first = 256 + bank * BANK_PALETTES * 16;

        for (int i = 0; bank >= 0 && i < BANK_PALETTES * 16; i++)
        {
            unsigned from = sBanks[bank].tileset->palettes[NUM_PALS_IN_PRIMARY][i];

            sGbaColors[first + i] = faded[0][from & 31] | faded[1][from >> 5 & 31] << 5 | faded[2][from >> 10 & 31] << 10;
            sColors[first + i] = ToScreen(sGbaColors[first + i]);
        }
    }
}

static unsigned InLight(unsigned color, u8 light[3][32])
{
    return light[0][color & 31] | light[1][color >> 5 & 31] << 5 | light[2][color >> 10 & 31] << 10;
}

/* Day and night, on the world and not on the text. */
static void LightColors(int count)
{
    u8 light[3][32];

    memcpy(sSpriteColors, (const u16 *)PLTT + 256, sizeof(sSpriteColors));
    if (!Extras_Light(light))
        return;
    for (int i = 0; i < count; i++)
    {
        sGbaColors[i] = InLight(sGbaColors[i], light);
        sColors[i] = ToScreen(sGbaColors[i]);
    }
    for (int i = 0; i < 256; i++)
        sSpriteColors[i] = InLight(sSpriteColors[i], light);
}

static void TakeColors(void)
{
    bool banks = false;

    for (int i = 0; i < 256; i++)
    {
        sGbaColors[i] = ((const u16 *)PLTT)[i] & 0x7FFF;
        sColors[i] = ToScreen(sGbaColors[i]);
    }
    for (int p = 0; p < sPlaceCount; p++)
        banks |= sPlaces[p].bank != 0;
    if (banks)
        FadeBanks();
    LightColors(banks ? COLORS : 256);
}

/* ── All of it ────────────────────────────────────────────────────────────── */

void Wide_Draw(u16 *picture)
{
    static u8 sMaskRoom[SCREEN_W][SCREEN_H];
    bool plain;

    sOut = picture;
    if (REG_DISPCNT & DISPCNT_FORCED_BLANK)
    {
        memset(picture, 0xFF, SCREEN_W * SCREEN_H * sizeof(*picture));
        return;
    }
    if (!sShowTransition)
        TakeChangedTiles();
    DrawDirtyCells();
    TakeColors();
    FindParts();
    plain = GroundIsPlain();
    if (plain && !(sLines[0].blend & LAYER_TEXT) && WindowsAreOpen())
    {
        sMask = NULL;
        DrawGround();
    }
    else
    {
        sMask = sMaskRoom;
        for (int at = 0; at < SCREEN_H; at++)
        {
            const struct Line *line = LineOf(SCREEN_H - 1 - at);

            if (REG_DISPCNT & (DISPCNT_WIN0_ON | DISPCNT_WIN1_ON))
                MaskRow(at, line, line - sLines);
            else
                for (int x = 0; x < SCREEN_W; x++)
                    sMask[x][at] = 0x3F;
        }
        if (plain)
        {
            DrawGround();
            for (int i = 0; i < SCREEN_W * SCREEN_H; i++)
                if (!(sMask[0][i] & 0x0E))
                    sOut[i] = sColors[0];
        }
        else
            DrawGroundSlowly();
    }
    for (unsigned priority = 3; priority > 0; priority--)
        DrawSprites(priority);
    DrawText();
    DrawSprites(0);
}
