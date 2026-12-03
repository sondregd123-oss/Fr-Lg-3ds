#ifndef GUARD_3DS_WIDE_H
#define GUARD_3DS_WIDE_H

/* The bridge's side of the wide field (src/3ds_wide.c); the game's is
 * compat/port_wide.h. */

#include <stdbool.h>
#include <stdint.h>

/* Around the game's V-blank handler: they see whether it was the field's. */
void Wide_BeginVBlank(void);
void Wide_EndVBlank(void);
/* Whether the next picture is the field's. */
bool Wide_Active(void);
/* Remembers the registers as they are on this line, 0 to 159. */
void Wide_TakeLine(int line);
/* Draws the field into a top screen picture (CtrPlatform_TopPicture). */
void Wide_Draw(uint16_t *picture);
void Wide_Reset(void);

#endif
