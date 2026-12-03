#ifndef GUARD_3DS_EXTRAS_H
#define GUARD_3DS_EXTRAS_H

/* The bridge's side of the optional settings (src/3ds_extras.c); the game's is
 * compat/port_extras.h. */

#include <stdbool.h>
#include <stdint.h>

void Extras_Load(void);
/* From a file, or from what was to take its place. */
void Extras_Read(const char *path, const char *newPath);
/* Each step: writes the settings to the card once they have stayed the same. */
void Extras_Step(void);
/* Before the program ends: at once. */
void Extras_Flush(void);

void Extras_Set(int extra, int value);
int Extras_Count(int extra); /* how many values it has */
const char *Extras_Name(int extra);
const char *Extras_Value(int extra);
/* Whether it is OFF or ON. */
bool Extras_IsSwitch(int extra);
/* Whether it is something to do, and doing it. */
bool Extras_IsAction(int extra);
void Extras_Act(int extra);
/* The chosen item's name, in the game's characters. */
const uint8_t *Extras_ItemName(void);

/* Minutes since midnight, as day and night go. */
int Extras_Minute(void);
/* The light outdoors at this time: what becomes of each step of red, green and
 * blue. False when colours stay as they are. */
bool Extras_Light(uint8_t light[3][32]);

#endif
