#ifndef GUARD_3DS_BOTTOM_H
#define GUARD_3DS_BOTTOM_H

/* The touch menu on the bottom screen (src/3ds_bottom.c). */

#include <stdbool.h>
#include <stdint.h>

/* Once each game step: follows the finger, and draws what has changed. */
void Bottom_Step(void);
/* Whether the top screen keeps its picture for now, and whether the game's
 * picture goes to the bottom screen instead: a screen that a tap opened. */
bool Bottom_HoldsTop(void);
bool Bottom_WantsPicture(void);
void Bottom_TakePicture(const uint16_t *pixels);
/* The buttons for the game: those held, with what is touched. */
uint16_t Bottom_Keys(uint16_t held);
/* The game starts again from its title. */
void Bottom_Reset(void);
/* The menu's picture, as CtrPlatform_ShowBottom takes it. */
const uint16_t *Bottom_Canvas(void);

#endif
