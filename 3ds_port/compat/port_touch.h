#ifndef GUARD_PORT_TOUCH_H
#define GUARD_PORT_TOUCH_H

/*
 * Where the game takes up what was tapped on the bottom screen's touch menu
 * (src/3ds_bottom.c). A tap never opens a screen by itself: it stands in for
 * the START button and for the choice in the START menu.
 */

#include "gba/types.h"

/* Asked when the player could open the START menu: whether to. */
bool8 Port_StartMenuWanted(bool8 startPressed);

/* Asked when the START menu waits for a button: the entry that was tapped, as
 * its place in `options`, or one of these. A menu that a tap opened closes
 * when there is nothing more to choose. */
#define PORT_START_MENU_NOTHING (-1)
#define PORT_START_MENU_CLOSE   (-2)
int Port_StartMenuTouched(const u8 *options, int count);

/* Whether a tap opened the START menu: coming back from a screen then leads to
 * the field and not to the menu. */
bool8 Port_StartMenuWasTouched(void);

/* The party slot for the cursor when the party screen opens: 0 if no Pokemon
 * was tapped. */
u8 Port_TappedMon(void);

/*
 * In a battle, each step that the game waits for a choice, before it reads the
 * buttons: a tap moves the game's cursor and becomes a press of A or B.
 */
void Port_BattleAction(void);
bool8 Port_BattleMove(void); /* whether the cursor went to another move */
void Port_BattleTarget(void);
void Port_BattleYesNo(void);
/* When the game opens the bag: the ball that was tapped, taken from the bag,
 * instead. ITEM_NONE if none was. */
u16 Port_TakeThrownBall(void);
/* When the bag or the party screen opens: it goes to the bottom screen if a tap
 * asked for it. */
void Port_BattleScreenOpens(void);

/* Graphics that the touch menu shows, static in region_map.c. */
enum
{
    PORT_MAP_TILES,
    PORT_MAP_PALETTE,
    PORT_MAP_RED,
    PORT_MAP_RED_PALETTE,
    PORT_MAP_LEAF,
    PORT_MAP_LEAF_PALETTE,
    PORT_MAP_CURSOR,
    PORT_MAP_CURSOR_PALETTE,
    PORT_MAP_LAYOUTS /* + region */
};
const void *Port_MapGraphic(int what);
/* Where the player is on the region map. False where the map doesn't go. */
bool8 Port_GetMapPosition(u8 *region, u8 *x, u8 *y);
/* The map section (MAPSEC_) on a square of the map, MAPSEC_NONE for none. */
int Port_GetMapSectionAt(u8 region, int x, int y);

/* The signs for a held item and for mail, static in party_menu.c. */
const void *Port_HoldIcons(void);
const u16 *Port_HoldIconPalette(void);

/* The same for the badges, static in trainer_card.c. */
const void *Port_BadgeTiles(void);
const u16 *Port_BadgePalette(void);

#endif
