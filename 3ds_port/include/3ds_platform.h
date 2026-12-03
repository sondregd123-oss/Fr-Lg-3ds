#ifndef GUARD_3DS_PLATFORM_H
#define GUARD_3DS_PLATFORM_H

/*
 * The plain C boundary between the two kinds of translation unit.
 *
 * Native units (main_3ds.c: libctru) implement the CtrPlatform_* calls; bridge
 * units (3ds_game_bridge.c: game headers) implement CtrGame_*. Neither side's
 * types appear here: no libctru header and no game header, only <stdbool.h>
 * and <stdint.h>.
 *
 * The frame model follows Emerald 3DS (https://github.com/ZallaxDev/emerald-3ds,
 * CC BY-NC-SA 4.0): AgbMain keeps its own loop, and every VBlankIntrWait is
 * the frame boundary, where the bridge runs the game's VBlank handler and the
 * native side presents and reads input.
 */

#include <stdbool.h>
#include <stdint.h>

/* ── Native side (main_3ds.c) ─────────────────────────────────────────────── */

/* Graphics, the log console and RomFS. False if RomFS could not be mounted. */
bool CtrPlatform_Init(void);
/* Start of a frame: services the system and reads input. False when the
 * application should exit (HOME menu close, power off). */
bool CtrPlatform_BeginFrame(void);
/* The top screen's next picture, presented by CtrPlatform_EndFrame: RGB565,
 * columns from left to right, each from the bottom up. NULL if there is none. */
#define CTR_TOP_WIDTH  400
#define CTR_TOP_HEIGHT 240
uint16_t *CtrPlatform_TopPicture(void);
/* Fills it with the GBA picture of this frame, one and a half times its size:
 * 240x160 pixels, row by row, in the GBA's 15-bit colour (red in bits 0-4, green
 * 5-9, blue 10-14; bit 15 ignored), with `margin` pixels more on both sides of
 * each row. */
#define CTR_GBA_WIDTH  240
#define CTR_GBA_HEIGHT 160
void CtrPlatform_DrawGbaFrame(const uint16_t *pixels, int margin);
/* Whether there is time to draw this frame. The game steps 60 times a second
 * whatever the picture costs: when a frame ran over, the next ones are stepped
 * without being drawn until the game has caught up with the console. */
bool CtrPlatform_ShouldDraw(void);
/* End of a frame: presents it if it was drawn, then waits for the console's
 * VBlank unless the game is behind it. */
void CtrPlatform_EndFrame(bool drawn);
/* Held buttons in the GBA's KEYINPUT bit order (1 = pressed): A, B, SELECT,
 * START, RIGHT, LEFT, UP, DOWN, R, L. The Circle Pad doubles the D-pad. */
uint16_t CtrPlatform_GbaKeys(void);
/* Whether the touch screen is touched, and where. */
#define CTR_BOTTOM_WIDTH  320
#define CTR_BOTTOM_HEIGHT 240
bool CtrPlatform_Touch(int *x, int *y);
/* Puts a picture on the bottom screen: RGB565 in the framebuffer's layout,
 * columns from left to right, each from the bottom up. NULL shows the log as
 * it is now, which is also what is there until the first call. Only the
 * columns from `left` on are copied, `width` of them. */
void CtrPlatform_ShowBottom(const uint16_t *canvas, int left, int width);
/* The console's clock: seconds since 1970, in its own time zone. */
int64_t CtrPlatform_Seconds(void);
/* How fast the game runs: half steps for each of the console's VBlanks, 2 for the
 * GBA's speed. */
void CtrPlatform_SetSpeed(int halves);
/* Whether this step is one that a VBlank is waited for: all of them at the GBA's
 * speed. The others are neither drawn nor heard. */
bool CtrPlatform_StepCounts(void);
/* Puts a text in place of a file, by and by: the card can take a second. */
void CtrPlatform_WriteText(const char *path, const char *text);
void CtrPlatform_Shutdown(void);

/* Sound (3ds_audio.c). Init returns false, and the game runs silent, when NDSP
 * is unavailable (no DSP firmware). Queue takes one mixer frame: `frames`
 * interleaved stereo samples as 32-bit values with 1 << 23 to full scale. */
#define CTR_AUDIO_RATE 42060 /* 701 samples x 60 frames */
bool CtrAudio_Init(void);
void CtrAudio_Queue(const int32_t *interleaved, int frames);
void CtrAudio_Shutdown(void);
void CtrPlatform_Log(const char *message);
/* The system tick (a fixed 268 MHz clock, whatever the CPU speed), for timing. */
uint64_t CtrPlatform_Ticks(void);
float CtrPlatform_TicksToMs(uint64_t ticks);
void CtrPlatform_Fatal(const char *message) __attribute__((noreturn));

/* ── Game side (3ds_game_bridge.c) ────────────────────────────────────────── */

/* Resets the emulated GBA, loads the script and song bundles and enters
 * AgbMain, which does not return. */
void CtrGame_Init(void);

#endif
