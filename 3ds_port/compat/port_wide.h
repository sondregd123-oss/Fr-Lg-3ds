#ifndef GUARD_PORT_WIDE_H
#define GUARD_PORT_WIDE_H

/*
 * The world on the whole top screen (src/3ds_wide.c): 400x240 pixels of it where
 * the GBA shows 240x160, the same middle, so this much more on each side.
 */

#include "gba/types.h"

#define PORT_VIEW_X 80
#define PORT_VIEW_Y 40

struct Sprite;

/*
 * The field's camera (field_camera.c). Coordinates are those of the map grid,
 * as for MapGridGetMetatileIdAt.
 */
void Port_WideDrawAll(void);
void Port_WideDrawAt(int x, int y);
/* The camera went this many metatiles on. */
void Port_WideMoved(int dx, int dy);
/* The four tiles of a door's metatile, as the game draws them. */
void Port_WideDrawDoor(int x, int y, const u16 *tiles);
/* In the V-blank handler, when the game scrolls the field's backgrounds: how far
 * from its metatile (gSaveBlock1Ptr->pos) the GBA's screen starts, in pixels. */
void Port_WideScroll(int x, int y);
/* In a battle transition's V-blank handler: the field is still what is shown. */
void Port_WideTransition(void);
/* From its task, in all of them: BG0 is the transition's picture, not text. */
void Port_WideTransitionRuns(void);

/* Sprites (sprite.c): hardware coordinates are too few bits for this screen, so
 * each entry's whole ones are kept beside it. */
void Port_WideSpritesBegin(void);
void Port_WideSpriteAdded(const struct Sprite *sprite, int first, int end);
void Port_WideSpritesLoaded(void);
/* field_weather_effects.c: one of the fog's sprites, which repeat for ever. */
bool8 Port_IsFogSprite(const struct Sprite *sprite);

#endif
