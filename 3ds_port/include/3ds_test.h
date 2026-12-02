#ifndef GUARD_3DS_TEST_H
#define GUARD_3DS_TEST_H

/* Scripted test runs (src/3ds_test.c): inert unless the script file exists. */

#include <stdbool.h>
#include <stdint.h>

bool Test_Init(void);
/* The save file a test run uses instead of the player's, or NULL. */
const char *Test_SavePath(void);
/* A line in the test's log file, stamped with the game step. */
void Test_Log(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* Whether this step's picture will be written, so must be drawn. */
bool Test_NeedsPicture(void);
/* Runs this step's commands; the picture is this step's if it was drawn. */
void Test_Step(const uint16_t *pixels, uint32_t count);
/* The buttons to give the game: the script's, or those held. */
uint16_t Test_Keys(uint16_t held);
/* The same for the touch screen: whether it is touched, and where. */
bool Test_Touch(bool down, int *x, int *y);
bool Test_WantsToQuit(void);
/* Logs the words of a stack that look like return addresses, innermost first. */
void Test_LogStack(const uint32_t *from, const uint32_t *to);

#endif
