/*
 * Native entry point and platform services (libctru).
 *
 * The top screen shows the GBA picture, scaled 1.5x (nearest pixel) to
 * 360x240 and centred, written straight into the framebuffer. The bottom
 * screen is a text console for the log and a frame counter. Frames are paced
 * by the console's VBlank, and the buttons are read for the game.
 *
 * Structure after Emerald 3DS's 3ds_port/src/main_3ds.c and 3ds_platform.c
 * (Zallax and contributors, https://github.com/ZallaxDev/emerald-3ds,
 * CC BY-NC-SA 4.0), much reduced: no Citro3D compositor, audio, heap
 * override, HOME Menu forwarder or settings yet.
 */

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_platform.h"

/* PORT_LOG (compat/port_log.h) from game units lands on the console. */
unsigned char g_PortLogActive = 1;

static bool sRomfs;
static uint32_t sFrames;

/* ── Top screen ───────────────────────────────────────────────────────────── */
#define TOP_WIDTH  400
#define TOP_HEIGHT 240
/* The GBA picture scaled 1.5x: 360x240, with 20-pixel black margins. */
#define VIEW_WIDTH  (CTR_GBA_WIDTH * 3 / 2)
#define VIEW_HEIGHT (CTR_GBA_HEIGHT * 3 / 2)
#define VIEW_LEFT   ((TOP_WIDTH - VIEW_WIDTH) / 2)

/* GBA BGR555 to the framebuffer's RGB565, for every 15-bit colour. */
static u16 sColor565[0x8000];
/* How many of the two top framebuffers have had their black margins drawn:
 * the picture never touches the margins, so each is cleared once. */
static u32 sMarginsCleared;

static void InitTopScreen(void)
{
    for (u32 c = 0; c < 0x8000; c++)
    {
        u32 r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
        /* 5-bit green widened to 6 bits by repeating its top bit. */
        sColor565[c] = (u16)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
    }
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_TOP, true);
}

/*
 * Scaling by 1.5 repeats every other GBA column and row: GBA pixels 0, 1, 2, 3
 * become screen pixels 0-1, 2, 3-4, 5. So each GBA pixel is converted once,
 * written as rows a, a, b down its screen column, and an even GBA column's
 * screen column is copied once more beside it.
 */
void CtrPlatform_DrawGbaFrame(const uint16_t *pixels)
{
    u16 width, height;
    /* The framebuffer is the screen turned 90 degrees: 240 pixels per column,
     * columns left to right, each column from the bottom of the screen up. */
    u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &width, &height);

    if (fb == NULL || width != TOP_HEIGHT || height != TOP_WIDTH)
        return;
    if (sMarginsCleared < 2)
    {
        memset(fb, 0, TOP_WIDTH * TOP_HEIGHT * sizeof(u16));
        sMarginsCleared++;
    }
    for (u32 sx = 0; sx < CTR_GBA_WIDTH; sx++)
    {
        u32 x = VIEW_LEFT + (sx & 1 ? (sx * 3 + 1) / 2 : sx * 3 / 2);
        u16 *column = fb + x * TOP_HEIGHT;
        /* Screen row 0 is the last entry of the column. */
        u16 *out = column + TOP_HEIGHT - 1;
        const uint16_t *source = pixels + sx;

        for (u32 sy = 0; sy < CTR_GBA_HEIGHT; sy += 2)
        {
            u16 a = sColor565[source[0] & 0x7FFF];
            u16 b = sColor565[source[CTR_GBA_WIDTH] & 0x7FFF];

            out[0] = a;
            out[-1] = a;
            out[-2] = b;
            out -= 3;
            source += CTR_GBA_WIDTH * 2;
        }
        if (!(sx & 1))
            memcpy(column + TOP_HEIGHT, column, TOP_HEIGHT * sizeof(u16));
    }
}

void Port_Log_Printf(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

uint64_t CtrPlatform_Ticks(void)
{
    return svcGetSystemTick();
}

float CtrPlatform_TicksToMs(uint64_t ticks)
{
    return (float)((double)ticks * 1000.0 / SYSCLOCK_ARM11);
}

void CtrPlatform_Log(const char *message)
{
    printf("%s\n", message);
}

bool CtrPlatform_Init(void)
{
    Result rc;

    /* A New 3DS runs homebrew at the Old 3DS's 268 MHz without its L2 cache
     * unless asked; this asks for 804 MHz and the cache (no effect on an Old
     * 3DS). As Emerald 3DS does. */
    osSetSpeedupEnable(true);
    gfxInitDefault();
    InitTopScreen();
    consoleInit(GFX_BOTTOM, NULL);
    printf("FireRed 3DS (milestone 5)\n\n");

    rc = romfsInit();
    sRomfs = R_SUCCEEDED(rc);
    if (!sRomfs)
        printf("romfsInit failed: %08lX\n", (unsigned long)rc);
    /* Without NDSP the game still runs, silent. */
    CtrAudio_Init();
    return sRomfs;
}

bool CtrPlatform_BeginFrame(void)
{
    if (!aptMainLoop())
        return false;
    hidScanInput();
    return true;
}

void CtrPlatform_EndFrame(void)
{
    /* Row 20 of the console: a live count shows the game loop is running. */
    if (sFrames % 30 == 0)
        printf("\x1b[20;0Hframe %lu  \n", (unsigned long)sFrames);
    sFrames++;
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

uint16_t CtrPlatform_GbaKeys(void)
{
    /* KEY_UP and friends cover both the D-pad and the Circle Pad. */
    static const struct { u32 ctr; uint16_t gba; } map[] = {
        { KEY_A, 1 << 0 }, { KEY_B, 1 << 1 }, { KEY_SELECT, 1 << 2 }, { KEY_START, 1 << 3 },
        { KEY_RIGHT, 1 << 4 }, { KEY_LEFT, 1 << 5 }, { KEY_UP, 1 << 6 }, { KEY_DOWN, 1 << 7 },
        { KEY_R, 1 << 8 }, { KEY_L, 1 << 9 },
    };
    u32 held = hidKeysHeld();
    uint16_t keys = 0;

    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (held & map[i].ctr)
            keys |= map[i].gba;
    return keys;
}

void CtrPlatform_Shutdown(void)
{
    CtrAudio_Shutdown();
    if (sRomfs)
        romfsExit();
    gfxExit();
}

void CtrPlatform_Fatal(const char *message)
{
    printf("\n\x1b[31mFATAL:\x1b[0m %s\n\nPress START to exit.\n", message);
    while (aptMainLoop())
    {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
    CtrPlatform_Shutdown();
    exit(1);
}

int main(void)
{
    if (!CtrPlatform_Init())
        CtrPlatform_Fatal("RomFS could not be mounted");
    if (!CtrPlatform_BeginFrame())
    {
        CtrPlatform_Shutdown();
        return 0;
    }
    /* The game owns the loop from here: it returns only through exit(). */
    CtrGame_Init();
    CtrPlatform_Shutdown();
    return 0;
}
